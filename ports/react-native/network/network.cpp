// globalThis.__net over WinHTTP: see network.h and README.md.
//
// Each request and socket has worker threads that make blocking WinHTTP
// calls. Workers never touch JavaScript: they queue events, and
// rnx_network_tick hands them to the JavaScript callbacks on the main thread.
// Cancelling closes the WinHTTP handles, which ends the blocking calls.
//
// Nothing here logs. URLs (which carry tickets), headers and bodies only go
// to WinHTTP and back to JavaScript.
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

extern "C" {
#include "js-runtime.h"
}
#include "network.h"

namespace {

constexpr size_t maxBodyBytes = 64u << 20;
constexpr size_t maxMessageBytes = 64u << 20;
constexpr DWORD closeReplyTimeoutMs = 5000;
constexpr USHORT closeNoStatus = 1005;
constexpr USHORT closeAbnormal = 1006;
constexpr USHORT closeTooBig = 1009;

HINTERNET session;

std::wstring widen(const char *text, size_t length)
{
    std::wstring wide(MultiByteToWideChar(CP_UTF8, 0, text, (int)length, nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, (int)length, wide.data(), (int)wide.size());
    return wide;
}

std::string narrow(const wchar_t *text, size_t length)
{
    std::string utf8(WideCharToMultiByte(CP_UTF8, 0, text, (int)length, nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, (int)length, utf8.data(), (int)utf8.size(), nullptr, nullptr);
    return utf8;
}

// ---- Events, from workers to the main thread -------------------------------

enum class EventKind { FetchDone, FetchFailed, Open, Message, Error, Close };

struct Event {
    uint32_t id;
    EventKind kind;
    std::string text; // head, error message, protocol, close reason, or text message
    std::string body; // fetch body or binary message
    bool binary = false;
    int code = 0;
    bool clean = false;
};

std::mutex eventLock;
std::deque<Event> events;

void post(Event event)
{
    std::lock_guard guard{eventLock};
    events.push_back(std::move(event));
}

// ---- Connections ------------------------------------------------------------

struct Outgoing {
    bool close = false;
    bool binary = false;
    USHORT code = 0;
    std::string data; // message, or close reason
};

// Shared between the main thread and the workers of one request or socket.
struct Connection {
    uint32_t id;
    std::mutex lock;
    HINTERNET connect = nullptr, request = nullptr, socket = nullptr;
    std::atomic<bool> cancelled{false};
    std::atomic<DWORD> secureFailure{0};
    // WebSocket sending: a queue the sender thread drains, in order.
    std::condition_variable wake;
    std::deque<Outgoing> outgoing;
    bool receiving = true; // the receive loop runs; ends the sender
    bool closeSent = false;

    void keep(HINTERNET Connection::*slot, HINTERNET handle)
    {
        std::lock_guard guard{lock};
        if (cancelled) WinHttpCloseHandle(handle);
        else this->*slot = handle;
    }

    void release(HINTERNET Connection::*slot)
    {
        std::lock_guard guard{lock};
        if (this->*slot) WinHttpCloseHandle(this->*slot);
        this->*slot = nullptr;
    }

    void releaseAll()
    {
        release(&Connection::socket);
        release(&Connection::request);
        release(&Connection::connect);
    }

    void cancel()
    {
        cancelled = true;
        releaseAll();
        std::lock_guard guard{lock};
        receiving = false;
        wake.notify_all();
    }
};

// Main-thread state of an open request or socket.
struct Pending {
    JSValue callback;
    std::shared_ptr<Connection> connection;
    bool isSocket;
    bool isOpen = false;
    bool isClosing = false;
};

std::map<uint32_t, Pending> pending;
uint32_t lastId;

// ---- Errors -----------------------------------------------------------------

std::string describe(DWORD error, DWORD secureFailure)
{
    if (secureFailure & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CA || error == ERROR_WINHTTP_SECURE_INVALID_CA)
        return "the server's certificate is not signed by a trusted authority";
    if (secureFailure & WINHTTP_CALLBACK_STATUS_FLAG_CERT_CN_INVALID || error == ERROR_WINHTTP_SECURE_CERT_CN_INVALID)
        return "the server's certificate is for a different host name";
    if (secureFailure & WINHTTP_CALLBACK_STATUS_FLAG_CERT_DATE_INVALID || error == ERROR_WINHTTP_SECURE_CERT_DATE_INVALID)
        return "the server's certificate has expired or is not valid yet, or this console's clock is wrong";
    if (secureFailure & WINHTTP_CALLBACK_STATUS_FLAG_CERT_REVOKED || error == ERROR_WINHTTP_SECURE_CERT_REVOKED)
        return "the server's certificate has been revoked";
    if (secureFailure & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CERT || error == ERROR_WINHTTP_SECURE_INVALID_CERT)
        return "the server's certificate is invalid";
    if (secureFailure || error == ERROR_WINHTTP_SECURE_FAILURE || error == ERROR_WINHTTP_SECURE_CHANNEL_ERROR)
        return "the TLS handshake failed";
    switch (error) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "could not resolve the host name";
    case ERROR_WINHTTP_CANNOT_CONNECT: return "could not connect to the server";
    case ERROR_WINHTTP_CONNECTION_ERROR: return "the connection was reset";
    case ERROR_WINHTTP_TIMEOUT: return "the request timed out";
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: return "the server sent an invalid response";
    case ERROR_WINHTTP_OPERATION_CANCELLED: return "the request was cancelled";
    case ERROR_NOT_ENOUGH_MEMORY: return "out of memory";
    }
    return "WinHTTP error " + std::to_string(error);
}

// TLS details arrive through the status callback before the call fails.
void CALLBACK onStatus(HINTERNET, DWORD_PTR context, DWORD status, LPVOID information, DWORD length)
{
    if (status == WINHTTP_CALLBACK_STATUS_SECURE_FAILURE && context && information && length >= sizeof(DWORD))
        reinterpret_cast<Connection *>(context)->secureFailure |= *static_cast<DWORD *>(information);
}

// ---- URLs and requests ------------------------------------------------------

struct Target {
    std::wstring host, path;
    INTERNET_PORT port;
    bool secure;
};

// Error text for an unusable URL, or null. The URL itself is never quoted:
// it may carry a ticket or token.
const char *parseUrl(const char *url, size_t length, Target &target)
{
    std::string text{url, length};
    text.erase(std::min(text.find('#'), text.size()));
    if (!text.compare(0, 5, "ws://")) text.replace(0, 2, "http");
    else if (!text.compare(0, 6, "wss://")) text.replace(0, 3, "https");
    std::wstring wide = widen(text.data(), text.size());
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof parts;
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = parts.dwSchemeLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wide.c_str(), (DWORD)wide.size(), 0, &parts) || !parts.dwHostNameLength) return "invalid URL";
    if (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) return "unsupported URL scheme";
    target.host.assign(parts.lpszHostName, parts.dwHostNameLength);
    target.path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
    target.path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    if (target.path.empty() || target.path[0] != L'/') target.path.insert(0, L"/");
    target.port = parts.nPort;
    target.secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    return nullptr;
}

// Opens the request with what both fetch and WebSocket need. Returns the
// request handle, or null with GetLastError set (0 when cancelled).
HINTERNET openRequest(Connection &connection, const Target &target, const wchar_t *method, const std::wstring &headers)
{
    HINTERNET connect = WinHttpConnect(session, target.host.c_str(), target.port, 0);
    if (!connect) return nullptr;
    connection.keep(&Connection::connect, connect);
    HINTERNET request = WinHttpOpenRequest(connect, method, target.path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, target.secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request) return nullptr;
    connection.keep(&Connection::request, request);
    if (connection.cancelled) {
        SetLastError(0);
        return nullptr;
    }
    // JavaScript follows redirects itself, and sees every status as is.
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
    DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof disabled);
    DWORD noLogon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    WinHttpSetOption(request, WINHTTP_OPTION_AUTOLOGON_POLICY, &noLogon, sizeof noLogon);
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&connection);
    WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof context);
    // Header lines from JavaScript, one at a time so each replaces a default.
    for (size_t start = 0; start < headers.size();) {
        size_t end = headers.find(L"\r\n", start);
        if (end == std::wstring::npos) end = headers.size();
        if (end > start && !WinHttpAddRequestHeaders(request, headers.c_str() + start, (DWORD)(end - start),
                WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE))
            return nullptr;
        start = end + 2;
    }
    return request;
}

std::string queryRawHeaders(HINTERNET request)
{
    DWORD size = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size,
        WINHTTP_NO_HEADER_INDEX);
    std::wstring raw(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw.data(), &size,
            WINHTTP_NO_HEADER_INDEX))
        return {};
    raw.resize(size / sizeof(wchar_t));
    while (!raw.empty() && (raw.back() == L'\n' || raw.back() == L'\r' || raw.back() == L'\0')) raw.pop_back();
    return narrow(raw.data(), raw.size());
}

void runFetch(std::shared_ptr<Connection> connection, std::wstring method, Target target, std::wstring headers,
    bool hasBody, std::string body)
{
    auto fail = [&](DWORD error) {
        if (!connection->cancelled)
            post({connection->id, EventKind::FetchFailed, describe(error, connection->secureFailure)});
        connection->releaseAll();
    };
    HINTERNET request = openRequest(*connection, target, method.c_str(), headers);
    if (!request) return fail(GetLastError());
    void *data = hasBody ? body.data() : WINHTTP_NO_REQUEST_DATA;
    DWORD length = hasBody ? (DWORD)body.size() : 0;
    if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, data, length, length, 0)
        || !WinHttpReceiveResponse(request, nullptr))
        return fail(GetLastError());
    std::string head = queryRawHeaders(request);
    std::string received;
    for (;;) {
        DWORD available = 0, read = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) return fail(GetLastError());
        if (!available) break;
        if (received.size() + available > maxBodyBytes) {
            if (!connection->cancelled) post({connection->id, EventKind::FetchFailed, "the response body is larger than 64 MB"});
            return connection->releaseAll();
        }
        size_t at = received.size();
        received.resize(at + available);
        if (!WinHttpReadData(request, received.data() + at, available, &read)) return fail(GetLastError());
        received.resize(at + read);
        if (!read) break;
    }
    connection->releaseAll();
    if (!connection->cancelled) post({connection->id, EventKind::FetchDone, std::move(head), std::move(received)});
}

// ---- WebSockets -------------------------------------------------------------

void runSender(std::shared_ptr<Connection> connection)
{
    std::unique_lock guard{connection->lock};
    for (;;) {
        connection->wake.wait(guard, [&] { return !connection->outgoing.empty() || !connection->receiving; });
        if (!connection->receiving) return;
        Outgoing message = std::move(connection->outgoing.front());
        connection->outgoing.pop_front();
        HINTERNET socket = connection->socket;
        if (!socket) return;
        guard.unlock();
        if (message.close) {
            WinHttpWebSocketShutdown(socket, message.code, message.data.empty() ? nullptr : message.data.data(),
                (DWORD)message.data.size());
            guard.lock();
            connection->closeSent = true;
            // The receive loop ends with the server's reply. A server that
            // never replies gets its socket closed; the loop then reports 1006.
            if (!connection->wake.wait_for(guard, std::chrono::milliseconds(closeReplyTimeoutMs),
                    [&] { return !connection->receiving; })) {
                guard.unlock();
                connection->release(&Connection::socket);
            }
            return;
        }
        // Sending and receiving may overlap; the sends of one socket do not.
        WinHttpWebSocketSend(socket,
            message.binary ? WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE : WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
            message.data.empty() ? nullptr : message.data.data(), (DWORD)message.data.size());
        guard.lock();
    }
}

void runSocket(std::shared_ptr<Connection> connection, Target target, std::wstring headers)
{
    const uint32_t id = connection->id;
    auto fail = [&](std::string message) {
        if (connection->cancelled) return;
        post({id, EventKind::Error, std::move(message)});
        post({id, EventKind::Close, "", "", false, closeAbnormal, false});
    };
    HINTERNET request = openRequest(*connection, target, L"GET", headers);
    if (!request
        || !WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0)
        || !WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
        || !WinHttpReceiveResponse(request, nullptr)) {
        DWORD error = GetLastError();
        connection->releaseAll();
        return fail(describe(error, connection->secureFailure));
    }
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
        &status, &size, WINHTTP_NO_HEADER_INDEX);
    wchar_t protocol[256] = L"";
    DWORD protocolSize = sizeof protocol;
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, L"Sec-WebSocket-Protocol", protocol, &protocolSize,
            WINHTTP_NO_HEADER_INDEX))
        protocolSize = 0;
    HINTERNET socket = status == 101 ? WinHttpWebSocketCompleteUpgrade(request, 0) : nullptr;
    connection->release(&Connection::request);
    connection->release(&Connection::connect);
    if (!socket) {
        connection->releaseAll();
        return fail(status == 101 ? describe(GetLastError(), 0)
                                  : "the server refused the WebSocket upgrade (HTTP " + std::to_string(status) + ")");
    }
    // Servers may stay quiet for long; the app decides when that is too long.
    DWORD forever = 0;
    WinHttpSetOption(socket, WINHTTP_OPTION_RECEIVE_TIMEOUT, &forever, sizeof forever);
    connection->keep(&Connection::socket, socket);
    if (connection->cancelled) return;
    post({id, EventKind::Open, narrow(protocol, protocolSize / sizeof(wchar_t))});
    std::thread{runSender, connection}.detach();

    std::string message;
    bool tooBig = false;
    std::unique_ptr<char[]> buffer{new char[64 * 1024]};
    for (;;) {
        DWORD read = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
        DWORD error = WinHttpWebSocketReceive(socket, buffer.get(), 64 * 1024, &read, &type);
        if (error) {
            bool closedByUs;
            {
                std::lock_guard guard{connection->lock};
                closedByUs = connection->closeSent;
            }
            if (!connection->cancelled) {
                if (!closedByUs) post({id, EventKind::Error, describe(error, connection->secureFailure)});
                post({id, EventKind::Close, "", "", false, closeAbnormal, false});
            }
            break;
        }
        if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
            USHORT code = closeNoStatus;
            char reason[WINHTTP_WEB_SOCKET_MAX_CLOSE_REASON_LENGTH];
            DWORD reasonLength = 0;
            if (WinHttpWebSocketQueryCloseStatus(socket, &code, reason, sizeof reason, &reasonLength)) reasonLength = 0;
            bool replied;
            {
                std::lock_guard guard{connection->lock};
                replied = connection->closeSent;
                connection->closeSent = true;
            }
            // Answer a close the server started, completing the handshake.
            if (!replied) WinHttpWebSocketShutdown(socket, code == closeNoStatus ? 1000 : code, nullptr, 0);
            if (!connection->cancelled) post({id, EventKind::Close, std::string{reason, reasonLength}, "", false, code, true});
            break;
        }
        bool isFinal = type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
        bool isBinary = type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE;
        if (!tooBig && message.size() + read > maxMessageBytes) {
            tooBig = true;
            std::lock_guard guard{connection->lock};
            connection->outgoing.push_back({true, false, closeTooBig, "message too big"});
            connection->wake.notify_all();
        }
        if (!tooBig) message.append(buffer.get(), read);
        if (isFinal) {
            if (!tooBig && !connection->cancelled) {
                Event event{id, EventKind::Message};
                (isBinary ? event.body : event.text) = std::move(message);
                event.binary = isBinary;
                post(std::move(event));
            }
            message.clear();
        }
    }
    {
        std::lock_guard guard{connection->lock};
        connection->receiving = false;
        connection->wake.notify_all();
    }
    connection->release(&Connection::socket);
}

// ---- The JavaScript binding -------------------------------------------------

std::wstring headerText(JSContext *context, JSValueConst value)
{
    size_t length = 0;
    const char *text = JS_ToCStringLen(context, &length, value);
    if (!text) return {};
    std::wstring wide = widen(text, length);
    JS_FreeCString(context, text);
    return wide;
}

Pending *findPending(JSContext *context, JSValueConst value)
{
    uint32_t id = 0;
    JS_ToUint32(context, &id, value);
    auto found = pending.find(id);
    return found == pending.end() ? nullptr : &found->second;
}

// The URL error is thrown at once, as upstream's runtime does, without the URL.
bool parseUrlArgument(JSContext *context, JSValueConst value, Target &target)
{
    size_t length = 0;
    const char *url = JS_ToCStringLen(context, &length, value);
    if (!url) return false;
    const char *error = parseUrl(url, length, target);
    JS_FreeCString(context, url);
    if (error) JS_ThrowTypeError(context, "%s", error);
    return !error;
}

uint32_t start(JSContext *context, JSValueConst callback, bool isSocket, std::shared_ptr<Connection> &connection)
{
    connection = std::make_shared<Connection>();
    connection->id = ++lastId;
    pending[connection->id] = {JS_DupValue(context, callback), connection, isSocket};
    return connection->id;
}

// __net.fetch(method, url, headerLines, body | null, callback) -> id
JSValue jsFetch(JSContext *context, JSValueConst, int, JSValueConst *argv)
{
    if (!session) return JS_ThrowTypeError(context, "networking is not available");
    if (!JS_IsFunction(context, argv[4])) return JS_ThrowTypeError(context, "fetch needs a callback");
    Target target;
    if (!parseUrlArgument(context, argv[1], target)) return JS_EXCEPTION;
    std::wstring method = headerText(context, argv[0]);
    std::string body;
    bool hasBody = JS_IsString(argv[3]);
    if (hasBody) {
        size_t length = 0;
        const char *text = JS_ToCStringLen(context, &length, argv[3]);
        if (!text) return JS_EXCEPTION;
        body.assign(text, length);
        JS_FreeCString(context, text);
    }
    std::shared_ptr<Connection> connection;
    uint32_t id = start(context, argv[4], false, connection);
    std::thread{runFetch, connection, std::move(method), std::move(target), headerText(context, argv[2]), hasBody,
        std::move(body)}
        .detach();
    return JS_NewUint32(context, id);
}

// __net.webSocketOpen(url, protocols, headerLines, callback) -> id
JSValue jsWebSocketOpen(JSContext *context, JSValueConst, int, JSValueConst *argv)
{
    if (!session) return JS_ThrowTypeError(context, "networking is not available");
    if (!JS_IsFunction(context, argv[3])) return JS_ThrowTypeError(context, "webSocketOpen needs a callback");
    Target target;
    if (!parseUrlArgument(context, argv[0], target)) return JS_EXCEPTION;
    std::wstring headers = headerText(context, argv[2]);
    std::wstring protocols = headerText(context, argv[1]);
    if (!protocols.empty()) headers += L"Sec-WebSocket-Protocol: " + protocols + L"\r\n";
    std::shared_ptr<Connection> connection;
    uint32_t id = start(context, argv[3], true, connection);
    std::thread{runSocket, connection, std::move(target), std::move(headers)}.detach();
    return JS_NewUint32(context, id);
}

void queue(Connection &connection, Outgoing message)
{
    std::lock_guard guard{connection.lock};
    connection.outgoing.push_back(std::move(message));
    connection.wake.notify_all();
}

// __net.webSocketSend(id, string | ArrayBuffer) -> bool
JSValue jsWebSocketSend(JSContext *context, JSValueConst, int, JSValueConst *argv)
{
    Pending *socket = findPending(context, argv[0]);
    if (!socket || !socket->isSocket || !socket->isOpen || socket->isClosing) return JS_FALSE;
    Outgoing message;
    if (JS_IsString(argv[1])) {
        size_t length = 0;
        const char *text = JS_ToCStringLen(context, &length, argv[1]);
        if (!text) return JS_EXCEPTION;
        message.data.assign(text, length);
        JS_FreeCString(context, text);
    } else {
        size_t length = 0;
        uint8_t *bytes = JS_GetArrayBuffer(context, &length, argv[1]);
        if (!bytes) return JS_EXCEPTION;
        message.data.assign(reinterpret_cast<char *>(bytes), length);
        message.binary = true;
    }
    queue(*socket->connection, std::move(message));
    return JS_TRUE;
}

// __net.webSocketClose(id, code, reason)
JSValue jsWebSocketClose(JSContext *context, JSValueConst, int, JSValueConst *argv)
{
    Pending *socket = findPending(context, argv[0]);
    if (!socket || !socket->isSocket || !socket->isOpen || socket->isClosing) return JS_UNDEFINED;
    uint32_t code = 1000;
    JS_ToUint32(context, &code, argv[1]);
    size_t length = 0;
    const char *reason = JS_ToCStringLen(context, &length, argv[2]);
    Outgoing message{true, false, (USHORT)code, reason ? std::string{reason, std::min<size_t>(length, 123)} : ""};
    JS_FreeCString(context, reason);
    socket->isClosing = true;
    queue(*socket->connection, std::move(message));
    return JS_UNDEFINED;
}

// __net.cancel(id): no callback runs for it afterwards.
JSValue jsCancel(JSContext *context, JSValueConst, int, JSValueConst *argv)
{
    uint32_t id = 0;
    JS_ToUint32(context, &id, argv[0]);
    auto found = pending.find(id);
    if (found == pending.end()) return JS_UNDEFINED;
    found->second.connection->cancel();
    JS_FreeValue(context, found->second.callback);
    pending.erase(found);
    return JS_UNDEFINED;
}

} // namespace

extern "C" void rnx_network_install(JSContext *context)
{
    if (!session) {
        session = WinHttpOpen(L"ReactNativeXbox/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session)
            session = WinHttpOpen(L"ReactNativeXbox/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                WINHTTP_NO_PROXY_BYPASS, 0);
        if (session) {
            // Connecting may take a while; a response may take as long as the app
            // waits (it can abort a fetch).
            WinHttpSetTimeouts(session, 0, 30000, 30000, 0);
            WinHttpSetStatusCallback(session, onStatus, WINHTTP_CALLBACK_FLAG_SECURE_FAILURE, 0);
        }
    }
    JSValue global = JS_GetGlobalObject(context);
    JSValue net = JS_NewObject(context);
    JS_SetPropertyStr(context, net, "fetch", JS_NewCFunction(context, jsFetch, "fetch", 5));
    JS_SetPropertyStr(context, net, "cancel", JS_NewCFunction(context, jsCancel, "cancel", 1));
    JS_SetPropertyStr(context, net, "webSocketOpen", JS_NewCFunction(context, jsWebSocketOpen, "webSocketOpen", 4));
    JS_SetPropertyStr(context, net, "webSocketSend", JS_NewCFunction(context, jsWebSocketSend, "webSocketSend", 2));
    JS_SetPropertyStr(context, net, "webSocketClose", JS_NewCFunction(context, jsWebSocketClose, "webSocketClose", 3));
    JS_SetPropertyStr(context, global, "__net", net);
    JS_FreeValue(context, global);
}

extern "C" void rnx_network_tick(JSContext *context)
{
    std::deque<Event> ready;
    {
        std::lock_guard guard{eventLock};
        ready.swap(events);
    }
    JsRuntime *runtime = js_runtime_from_context(context);
    for (Event &event : ready) {
        auto found = pending.find(event.id);
        if (found == pending.end()) continue; // cancelled
        JSValue callback = JS_DupValue(context, found->second.callback);
        bool isLast = event.kind == EventKind::FetchDone || event.kind == EventKind::FetchFailed
            || event.kind == EventKind::Close;
        if (event.kind == EventKind::Open) found->second.isOpen = true;
        if (isLast) {
            JS_FreeValue(context, found->second.callback);
            pending.erase(found);
        }
        JSValue arguments[4];
        int count = 0;
        switch (event.kind) {
        case EventKind::FetchDone:
            arguments[count++] = JS_NULL;
            arguments[count++] = JS_NewStringLen(context, event.text.data(), event.text.size());
            arguments[count++] = JS_NewStringLen(context, event.body.data(), event.body.size());
            break;
        case EventKind::FetchFailed:
            arguments[count++] = JS_NewStringLen(context, event.text.data(), event.text.size());
            arguments[count++] = JS_NewString(context, "");
            arguments[count++] = JS_NewString(context, "");
            break;
        case EventKind::Open:
        case EventKind::Error:
            arguments[count++] = JS_NewString(context, event.kind == EventKind::Open ? "open" : "error");
            arguments[count++] = JS_NewStringLen(context, event.text.data(), event.text.size());
            break;
        case EventKind::Message:
            arguments[count++] = JS_NewString(context, "message");
            arguments[count++] = event.binary
                ? JS_NewArrayBufferCopy(context, reinterpret_cast<const uint8_t *>(event.body.data()), event.body.size())
                : JS_NewStringLen(context, event.text.data(), event.text.size());
            break;
        case EventKind::Close:
            arguments[count++] = JS_NewString(context, "close");
            arguments[count++] = JS_NewStringLen(context, event.text.data(), event.text.size());
            arguments[count++] = JS_NewInt32(context, event.code);
            arguments[count++] = JS_NewBool(context, event.clean);
            break;
        }
        js_runtime_call(runtime, callback, count, arguments);
        for (int index = 0; index < count; index++) JS_FreeValue(context, arguments[index]);
        JS_FreeValue(context, callback);
    }
}
