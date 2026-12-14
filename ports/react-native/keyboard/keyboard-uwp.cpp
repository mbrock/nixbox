// The console's on-screen keyboard for keyboard.c. A CoreTextEditContext
// holds the field's text while the keyboard is up; the system keyboard edits
// it, and each edit goes back to keyboard.c. InputPane shows and hides it.
// All events arrive through the CoreWindow's dispatcher, which SDL_PollEvent
// pumps on the UI thread, so no locking is needed.
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Text.Core.h>
#include <winrt/Windows.UI.ViewManagement.h>

#include <string>

using namespace winrt;
using namespace winrt::Windows::UI::Text::Core;
using namespace winrt::Windows::UI::ViewManagement;

extern "C" void keyboard_system_changed(const char *utf8);
extern "C" void keyboard_system_closed(bool submit);

namespace {

CoreTextEditContext context{nullptr};
InputPane pane{nullptr};
event_token hidingToken{};
std::wstring buffer;
CoreTextRange selection{};
bool multiline;
bool closing;

void clamp(CoreTextRange &range) {
  int32_t size = static_cast<int32_t>(buffer.size());
  range.StartCaretPosition = std::min(std::max(range.StartCaretPosition, 0), size);
  range.EndCaretPosition = std::min(std::max(range.EndCaretPosition, range.StartCaretPosition), size);
}

void finish(bool submit) {
  if (closing) return;
  closing = true;
  keyboard_system_closed(submit);
}

void on_text_updating(CoreTextEditContext const &, CoreTextTextUpdatingEventArgs const &args) {
  CoreTextRange range = args.Range();
  clamp(range);
  std::wstring typed{args.Text()};
  // Enter in a one-line field submits instead of adding a line break.
  if (!multiline) {
    size_t lineBreak = typed.find_first_of(L"\r\n");
    if (lineBreak != std::wstring::npos) {
      typed.resize(lineBreak);
      buffer.replace(range.StartCaretPosition, range.EndCaretPosition - range.StartCaretPosition, typed);
      selection = {range.StartCaretPosition + static_cast<int32_t>(typed.size()), range.StartCaretPosition + static_cast<int32_t>(typed.size())};
      keyboard_system_changed(to_string(buffer).c_str());
      args.Result(CoreTextTextUpdatingResult::Succeeded);
      finish(true);
      return;
    }
  }
  for (auto &character : typed) {
    if (character == L'\r') character = L'\n';
  }
  buffer.replace(range.StartCaretPosition, range.EndCaretPosition - range.StartCaretPosition, typed);
  selection = args.NewSelection();
  clamp(selection);
  keyboard_system_changed(to_string(buffer).c_str());
}

void detach() {
  if (pane) pane.Hiding(hidingToken);
  if (context) context.NotifyFocusLeave();
  context = nullptr;
  pane = nullptr;
}

}  // namespace

extern "C" bool keyboard_system_show(const char *text, const char *title, bool isMultiline) {
  try {
    detach();
    buffer = to_hstring(text ? text : "").c_str();
    selection = {static_cast<int32_t>(buffer.size()), static_cast<int32_t>(buffer.size())};
    multiline = isMultiline;
    closing = false;

    context = CoreTextServicesManager::GetForCurrentView().CreateEditContext();
    context.Name(to_hstring(title ? title : ""));
    context.InputScope(isMultiline ? CoreTextInputScope::Text : CoreTextInputScope::Default);
    context.InputPaneDisplayPolicy(CoreTextInputPaneDisplayPolicy::Manual);
    context.TextRequested([](auto const &, CoreTextTextRequestedEventArgs const &args) {
      CoreTextTextRequest request = args.Request();
      CoreTextRange range = request.Range();
      clamp(range);
      request.Text(hstring(buffer.substr(range.StartCaretPosition, range.EndCaretPosition - range.StartCaretPosition)));
    });
    context.SelectionRequested([](auto const &, CoreTextSelectionRequestedEventArgs const &args) {
      args.Request().Selection(selection);
    });
    context.SelectionUpdating([](auto const &, CoreTextSelectionUpdatingEventArgs const &args) {
      selection = args.Selection();
      clamp(selection);
    });
    context.TextUpdating(on_text_updating);
    context.FocusRemoved([](auto const &, auto const &) { finish(!multiline); });

    pane = InputPane::GetForCurrentView();
    // Closing the keyboard (B, or its own close button) ends the edit. A
    // one-line field submits, as upstream's keyboard dialog did; a multiline
    // one, such as a chat composer, keeps its draft unsent.
    hidingToken = pane.Hiding([](auto const &, auto const &) { finish(!multiline); });
    context.NotifyFocusEnter();
    if (pane.TryShow()) return true;
  } catch (hresult_error const &) {
  }
  detach();
  return false;
}

extern "C" void keyboard_system_hide(void) {
  closing = true;
  InputPane current = pane;
  detach();
  try {
    if (current) current.TryHide();
  } catch (hresult_error const &) {
  }
}
