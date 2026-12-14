// nixbox-jsc.h: what probe.cpp does at start-up and teardown, as library calls.
#include "nixbox-jsc.h"
#include <cctype>
#include <string>

extern "C" int _putenv(const char *);

namespace JSC {
class JSGlobalObject;
// Exported from JavaScriptCore.lib; see probe.cpp and README.md.
class JSLockHolder {
public:
    explicit JSLockHolder(JSGlobalObject *);
    ~JSLockHolder();

private:
    void *m_vm; // RefPtr<VM>
};
} // namespace JSC

extern "C" void nixbox_jsc_initialize(const char *options)
{
    _putenv("Malloc=1");
    for (const char *p = options; p && *p;) {
        while (std::isspace(static_cast<unsigned char>(*p))) ++p;
        const char *end = p;
        while (*end && !std::isspace(static_cast<unsigned char>(*end))) ++end;
        if (end > p) _putenv(("JSC_" + std::string(p, end)).c_str()); // the UCRT copies it
        p = end;
    }
}

extern "C" void nixbox_jsc_release_context(JSGlobalContextRef context)
{
    // ~JSLockHolder drops its VM reference before unlocking, so releasing the
    // last context here destroys the VM under the lock.
    JSC::JSLockHolder lock{reinterpret_cast<JSC::JSGlobalObject *>(context)};
    JSGlobalContextRelease(context);
}
