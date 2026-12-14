// Whole-file storage for xpo-storage, protected at rest with DPAPI.
//
// The files live in the package's LocalState, which only this app can open.
// Each one is additionally sealed with CryptProtectData for the signed-in
// user, so a copy of the file (a backup, a dump of the drive) does not give
// away a saved session. A file is "XPO1" followed by the DPAPI blob. Writes go
// to a temporary file that is flushed and then renamed over the old one, so a
// crash or power loss leaves either the old contents or the new.
// Lean, so winsock.h does not define a second struct timeval (uwp-compat.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dpapi.h>
#include <stdlib.h>
#include <string.h>

#include "xpo-internal.h"

static const char magic[4] = {'X', 'P', 'O', '1'};
static const char entropyText[] = "nixbox xpo-storage";
static DWORD lastError;

uint32_t xpo_file_last_error(void) { return lastError; }

static wchar_t *wide_path(const char *path, const wchar_t *suffix) {
  int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
  if (count <= 0) return NULL;
  size_t suffixLength = suffix ? wcslen(suffix) : 0;
  wchar_t *result = calloc((size_t)count + suffixLength, sizeof(wchar_t));
  if (!result) return NULL;
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, result, count);
  if (suffix) wcscat(result, suffix);
  return result;
}

static XpoFileStatus status_from_error(DWORD error) {
  lastError = error;
  if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return XPO_FILE_MISSING;
  if (error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION) return XPO_FILE_DENIED;
  return XPO_FILE_IO;
}

static DATA_BLOB entropy(void) {
  return (DATA_BLOB){sizeof(entropyText) - 1, (BYTE *)entropyText};
}

static XpoFileStatus read_raw(const wchar_t *path, BYTE **data, DWORD *length) {
  HANDLE file = CreateFile2(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, NULL);
  if (file == INVALID_HANDLE_VALUE) return status_from_error(GetLastError());
  LARGE_INTEGER size;
  XpoFileStatus status = XPO_FILE_OK;
  if (!GetFileSizeEx(file, &size) || size.QuadPart > 64 * 1024 * 1024) {
    status = status_from_error(GetLastError());
  } else {
    *length = (DWORD)size.QuadPart;
    *data = malloc(*length + 1);
    DWORD done = 0;
    if (!*data) status = XPO_FILE_IO;
    while (status == XPO_FILE_OK && done < *length) {
      DWORD count = 0;
      if (!ReadFile(file, *data + done, *length - done, &count, NULL) || count == 0) status = status_from_error(GetLastError());
      done += count;
    }
    if (status != XPO_FILE_OK) free(*data);
  }
  CloseHandle(file);
  return status;
}

// Opens a protected file's contents into a malloc'd, NUL-terminated buffer.
static XpoFileStatus unprotect(const BYTE *raw, DWORD rawLength, char **data, size_t *length) {
  if (rawLength < sizeof(magic) || memcmp(raw, magic, sizeof(magic)) != 0) return XPO_FILE_CORRUPT;
  DATA_BLOB sealed = {rawLength - sizeof(magic), (BYTE *)raw + sizeof(magic)};
  DATA_BLOB salt = entropy();
  DATA_BLOB plain = {0};
  if (!CryptUnprotectData(&sealed, NULL, &salt, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &plain)) {
    lastError = GetLastError();
    return XPO_FILE_CORRUPT;
  }
  *data = malloc(plain.cbData + 1);
  if (*data) {
    memcpy(*data, plain.pbData, plain.cbData);
    (*data)[plain.cbData] = 0;
    *length = plain.cbData;
  }
  SecureZeroMemory(plain.pbData, plain.cbData);
  LocalFree(plain.pbData);
  return *data ? XPO_FILE_OK : XPO_FILE_IO;
}

XpoFileStatus xpo_file_read(const char *path, char **data, size_t *length) {
  wchar_t *wide = wide_path(path, NULL);
  if (!wide) return XPO_FILE_IO;
  BYTE *raw = NULL;
  DWORD rawLength = 0;
  XpoFileStatus status = read_raw(wide, &raw, &rawLength);
  free(wide);
  if (status != XPO_FILE_OK) return status;
  status = unprotect(raw, rawLength, data, length);
  free(raw);
  return status;
}

XpoFileStatus xpo_file_write(const char *path, const char *data, size_t length) {
  DATA_BLOB plain = {(DWORD)length, (BYTE *)data};
  DATA_BLOB salt = entropy();
  DATA_BLOB sealed = {0};
  if (!CryptProtectData(&plain, NULL, &salt, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &sealed)) {
    lastError = GetLastError();
    return XPO_FILE_UNPROTECTED;
  }
  wchar_t *target = wide_path(path, NULL);
  wchar_t *temporary = wide_path(path, L".tmp");
  XpoFileStatus status = XPO_FILE_IO;
  HANDLE file = target && temporary ? CreateFile2(temporary, GENERIC_WRITE, 0, CREATE_ALWAYS, NULL) : INVALID_HANDLE_VALUE;
  if (file == INVALID_HANDLE_VALUE) {
    if (target && temporary) status = status_from_error(GetLastError());
  } else {
    DWORD written = 0, sealedWritten = 0;
    bool ok = WriteFile(file, magic, sizeof(magic), &written, NULL) && written == sizeof(magic) &&
              WriteFile(file, sealed.pbData, sealed.cbData, &sealedWritten, NULL) && sealedWritten == sealed.cbData &&
              FlushFileBuffers(file);
    DWORD error = GetLastError();
    CloseHandle(file);
    if (ok && MoveFileExW(temporary, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      status = XPO_FILE_OK;
    } else {
      status = status_from_error(ok ? GetLastError() : error);
      DeleteFileW(temporary);
    }
  }
  LocalFree(sealed.pbData);
  free(target);
  free(temporary);
  return status;
}

XpoFileStatus xpo_file_delete(const char *path, bool *existed) {
  wchar_t *wide = wide_path(path, NULL);
  if (!wide) return XPO_FILE_IO;
  bool ok = DeleteFileW(wide);
  XpoFileStatus status = ok ? XPO_FILE_OK : status_from_error(GetLastError());
  free(wide);
  *existed = ok;
  return status == XPO_FILE_MISSING ? XPO_FILE_OK : status;
}

static double unix_ms(FILETIME time) {
  ULARGE_INTEGER ticks = {.LowPart = time.dwLowDateTime, .HighPart = time.dwHighDateTime};
  return (double)(ticks.QuadPart - 116444736000000000ULL) / 10000.0;
}

XpoFileStatus xpo_file_info(const char *path, XpoFileInfo *info) {
  *info = (XpoFileInfo){0};
  wchar_t *wide = wide_path(path, NULL);
  if (!wide) return XPO_FILE_IO;
  WIN32_FILE_ATTRIBUTE_DATA attributes;
  XpoFileStatus status = XPO_FILE_OK;
  if (!GetFileAttributesExW(wide, GetFileExInfoStandard, &attributes)) {
    status = status_from_error(GetLastError());
  } else {
    info->exists = true;
    info->isDirectory = (attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    info->modificationTime = unix_ms(attributes.ftLastWriteTime);
    info->size = (double)(((uint64_t)attributes.nFileSizeHigh << 32) | attributes.nFileSizeLow);
    // Report what a read returns, not the sealed size on disk.
    char *data = NULL;
    size_t length = 0;
    if (!info->isDirectory && xpo_file_read(path, &data, &length) == XPO_FILE_OK) {
      info->size = (double)length;
      SecureZeroMemory(data, length);
      free(data);
    }
  }
  free(wide);
  return status == XPO_FILE_MISSING ? XPO_FILE_OK : status;
}

bool xpo_directory_create(const char *path) {
  wchar_t *wide = wide_path(path, NULL);
  if (!wide) return false;
  bool ok = CreateDirectoryW(wide, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
  free(wide);
  return ok;
}

const char *xpo_file_status_name(XpoFileStatus status) {
  static const char *names[] = {"ok", "missing", "access denied", "I/O error", "not a protected file", "protection unavailable"};
  return names[status];
}
