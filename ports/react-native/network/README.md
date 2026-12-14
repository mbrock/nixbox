# Network

`fetch` and `WebSocket` for the React Native port, over WinHTTP. Upstream's
JavaScript in `packages/react-native/src/net` (fetch, Headers, Response,
AbortController, WebSocket) does the web API. This module supplies its native
side, `globalThis.__net`, in place of upstream's mbedTLS and Xbox 360 sockets.

## Using it

- Call `rnx_network_install(context)` before the bundle is evaluated, because
  the bundle installs `fetch` and `WebSocket` only if `__net` already exists.
- Call `rnx_network_tick(context)` once a frame on the JavaScript thread,
  before `js_runtime_tick`, so the promises it settles run in the same frame.
- In Meson, `subdir('nixbox/network')` sets `network_sources`, which the
  executable adds to its sources. It also sets `network_link_args`, which is
  empty because WindowsApp.lib already exports WinHTTP. The executable's
  include directories must reach `quickjs.h`, and `nixbox/network` holds
  `network.h`.
- The package manifest needs `internetClient`. A server on the local network
  also needs `privateNetworkClientServer`, which this module has not been
  tested without.

## What it does

`fetch` sends one request with the given method, headers and body, and returns
the status line and headers with the whole body. It does not follow redirects
or keep cookies; upstream's `fetch` follows redirects itself. It sends no
credentials of its own. `cancel` closes the request, and its callback never
runs.

`WebSocket` sends text and binary messages in order. Received messages arrive
whole, as strings for text and ArrayBuffers for binary. When the server closes
a socket, the module answers and reports the server's code and reason as a
clean close. When the app closes one, the module waits up to 5 seconds for the
server's reply before it drops the connection and reports 1006. A refused
upgrade, a lost connection or a TLS failure reports an error and then close
1006.

Each request and socket runs on its own threads, so a slow handshake never
stalls a frame. Those threads queue their results, and only
`rnx_network_tick` calls into JavaScript.

## Security and limits

- TLS uses Windows' certificate checks unchanged. The module never turns
  any of them off, so an expired, not yet valid, untrusted or wrong-host
  certificate fails the request. The error names the reason.
- Nothing is logged. Errors never include URLs, headers or bodies, so tickets
  and tokens in them stay out of logs.
- Response bodies and socket messages are capped at 64 MB. A larger message
  closes the socket with 1009.
- Connecting and sending time out after 30 seconds. Waiting for a response
  or a socket message never times out, and the app's `AbortController` limits
  it instead.

## Tests

`test/run.ts` runs upstream's network checks (`tests/net/net-checks.ts`)
under Wine with upstream's fixture servers and a local certificate authority.
`test/harness.c` is a console host that drives the module the way the app's
frame loop does, and `test/trust-root.c` trusts the test authority inside a
throwaway Wine prefix. Run it with Wine on the path, from the repository root:

```sh
nix develop .#sbcl-platform-probe -c bun ports/react-native/network/test/run.ts \
  <react-native-xbox-360 checkout at upstream.nix's rev>
```

All 40 checks pass, covering http, https, ws and wss. They cover JSON, form
POST with an authorization header, chunked, redirected, 404, 2 MB and UTF-8
responses, abort, refused connections, socket echo, 1 MB messages, server
push, client and server close, and refused upgrades. TLS handshakes left the
frame loop running, with no frame taking longer than 5 ms. Every certificate
the checks expect to fail does fail.

Wine differs from the console in three places, which the runner adjusts:

- Wine accepts a certificate for an IP address only through a DNS name, so
  the `https://127.0.0.1` check is skipped.
- Wine reports every rejected certificate as a generic handshake failure, so
  the checks confirm that the request failed but not the reason given.
- Upstream accepts certificates that are not valid yet, because Xbox 360
  clocks are often wrong. Windows rejects them, and the checks expect that.

These three behaviors still need a run on the console.
