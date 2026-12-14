// Upstream embeds its JavaScript prelude with GNU assembler .incbin; C23
// #embed does the same in C. app.nix points js-runtime.c at the length.
#include <stddef.h>

const char js_prelude_source[] = {
#embed "../native/js/js-prelude.js"
  , 0};
const size_t js_prelude_source_length = sizeof(js_prelude_source) - 1;
