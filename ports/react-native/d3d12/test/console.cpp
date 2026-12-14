// A CoreApplication shell for the backend's console test: the same window
// hand-off the React Native app makes, then test/scenes.c, animated.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <unknwn.h>

#include <string>
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.UI.Core.h>

#include "gpu-d3d12.h"

extern "C" int rnx_scenes_console(int (*pump)(void));

using namespace winrt;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::UI::Core;

namespace {
CoreWindow window{nullptr};
bool closed = false;

int pump() {
    window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
    return !closed;
}

// Device Portal's file explorer shows LocalState/error.txt.
void record(std::string const& text) {
    const auto path = Windows::Storage::ApplicationData::Current().LocalFolder().Path() + L"\\error.txt";
    handle file(CreateFile2(path.c_str(), GENERIC_WRITE, 0, CREATE_ALWAYS, nullptr));
    DWORD written = 0;
    WriteFile(file.get(), text.data(), DWORD(text.size()), &written, nullptr);
}
}  // namespace

struct View : implements<View, IFrameworkViewSource, IFrameworkView> {
    IFrameworkView CreateView() { return *this; }
    void Initialize(CoreApplicationView const& view) {
        view.Activated([](auto&&, auto&&) { CoreWindow::GetForCurrentThread().Activate(); });
    }
    void SetWindow(CoreWindow const& coreWindow) {
        window = coreWindow;
        window.Closed([](auto&&, auto&&) { closed = true; });
    }
    void Load(hstring const&) {}
    void Uninitialize() {}
    void Run() {
        gpu_d3d12_set_core_window(winrt::get_unknown(window));
        if (rnx_scenes_console(pump)) {
            record(std::string(gpu_d3d12_error() ? gpu_d3d12_error() : "unknown failure") + "\r\n");
            ExitProcess(1);
        }
    }
};

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    init_apartment();
    CoreApplication::Run(make<View>());
}
