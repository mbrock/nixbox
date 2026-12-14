// fetch and WebSocket transport for the React Native port, over WinHTTP.
//
// rnx_network_install defines globalThis.__net, the native interface of
// upstream's packages/react-native/src/net (fetch, Headers, Response,
// AbortController, WebSocket). Call it before the bundle is evaluated: the
// bundle installs those globals only if __net exists by then.
//
// rnx_network_tick delivers finished requests and socket events to
// JavaScript. Call it once a frame on the thread that runs JavaScript; no
// callback ever runs anywhere else, nor inside the call that started the
// request.
#pragma once

#include "quickjs.h"

#ifdef __cplusplus
extern "C" {
#endif

void rnx_network_install(JSContext *context);
void rnx_network_tick(JSContext *context);

#ifdef __cplusplus
}
#endif
