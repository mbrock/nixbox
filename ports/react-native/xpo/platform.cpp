// WinRT queries behind xpo-device: signed-in users, OS version, the app's
// memory headroom, and the wired network link. User names need the
// userAccountInformation capability in the manifest; without it Windows
// returns empty names and the gamertag is null.
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.System.UserProfile.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.System.Profile.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "xpo-internal.h"

using namespace winrt;
using namespace winrt::Windows::System;

namespace {
std::mutex usersLock;
std::condition_variable usersReady;
bool isUsersDone;
std::vector<XpoUser> users;

void copy(char *target, size_t capacity, hstring const &text) {
  std::snprintf(target, capacity, "%s", to_string(text).c_str());
}

void query_users() {
  std::vector<XpoUser> found;
  try {
    init_apartment();
    for (User const &user : User::FindAllAsync().get()) {
      XpoUser entry{};
      auto status = user.AuthenticationStatus();
      entry.signInState = status == UserAuthenticationStatus::RemotelyAuthenticated  ? 2
                          : status == UserAuthenticationStatus::LocallyAuthenticated ? 1
                                                                                     : 0;
      std::vector<hstring> wanted{KnownUserProperties::DisplayName(), KnownUserProperties::AccountName()};
      auto names = user.GetPropertiesAsync(single_threaded_vector(std::move(wanted)).GetView()).get();
      hstring name = unbox_value_or<hstring>(names.TryLookup(KnownUserProperties::DisplayName()), L"");
      if (name.empty()) name = unbox_value_or<hstring>(names.TryLookup(KnownUserProperties::AccountName()), L"");
      copy(entry.gamertag, sizeof(entry.gamertag), name);
      found.push_back(entry);
    }
  } catch (hresult_error const &error) {
    std::printf("xpo: user query failed: 0x%08X %s\n", static_cast<unsigned>(error.code()), to_string(error.message()).c_str());
  }
  std::lock_guard lock{usersLock};
  users = std::move(found);
  isUsersDone = true;
  usersReady.notify_all();
}
}  // namespace

extern "C" void xpo_platform_start(void) {
  static bool isStarted;
  if (isStarted) return;
  isStarted = true;
  std::thread{query_users}.detach();
}

extern "C" bool xpo_platform_user(int index, XpoUser *user) {
  std::unique_lock lock{usersLock};
  usersReady.wait_for(lock, std::chrono::milliseconds(500), [] { return isUsersDone; });
  if (index < 0 || static_cast<size_t>(index) >= users.size()) return false;
  *user = users[index];
  return true;
}

extern "C" void xpo_platform_os_version(char *version, size_t capacity) {
  std::snprintf(version, capacity, "unknown");
  try {
    uint64_t value = std::stoull(to_string(Profile::AnalyticsInfo::VersionInfo().DeviceFamilyVersion()));
    std::snprintf(version, capacity, "%u.%u.%u.%u", unsigned(value >> 48), unsigned(value >> 32 & 0xFFFF),
                  unsigned(value >> 16 & 0xFFFF), unsigned(value & 0xFFFF));
  } catch (...) {
  }
}

extern "C" void xpo_platform_device_family(char *family, size_t capacity) {
  family[0] = 0;
  try {
    copy(family, capacity, Profile::AnalyticsInfo::VersionInfo().DeviceFamily());
  } catch (...) {
  }
}

// The user's first preferred language, such as "en-US", and home region,
// such as "US".
extern "C" void xpo_platform_locale(char *language, size_t languageCapacity, char *region, size_t regionCapacity) {
  language[0] = region[0] = 0;
  try {
    auto languages = UserProfile::GlobalizationPreferences::Languages();
    if (languages.Size() > 0) copy(language, languageCapacity, languages.GetAt(0));
    copy(region, regionCapacity, UserProfile::GlobalizationPreferences::HomeGeographicRegion());
  } catch (...) {
  }
}

// How much more the app may allocate before reaching its memory limit.
extern "C" double xpo_platform_free_memory(void) {
  try {
    uint64_t limit = MemoryManager::AppMemoryUsageLimit(), usage = MemoryManager::AppMemoryUsage();
    return limit > usage ? static_cast<double>(limit - usage) : 0;
  } catch (...) {
    return 0;
  }
}

// Upstream's XNet bits: 0x01 active, 0x02 100 Mb/s, 0x04 10 Mb/s. Only a
// wired connection (IANA type 6) counts; duplex is not reported.
extern "C" uint32_t xpo_platform_ethernet_link(void) {
  try {
    using namespace winrt::Windows::Networking::Connectivity;
    ConnectionProfile profile = NetworkInformation::GetInternetConnectionProfile();
    if (!profile || profile.GetNetworkConnectivityLevel() == NetworkConnectivityLevel::None) return 0;
    NetworkAdapter adapter = profile.NetworkAdapter();
    if (!adapter || adapter.IanaInterfaceType() != 6) return 0;
    uint64_t speed = adapter.InboundMaxBitsPerSecond();
    return 0x01 | (speed >= 100000000 ? 0x02 : speed >= 10000000 ? 0x04 : 0);
  } catch (...) {
    return 0;
  }
}
