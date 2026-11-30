#include <coral/drm/win/WinHttpDrmLicenseCallback.h>

#include <windows.h>
#include <winhttp.h>

#include <cstdio>
#include <memory>
#include <utility>

namespace coral {
namespace {

std::string extractTag(const std::string& xml, const std::string& tag) {
  const std::string open = "<" + tag;
  const size_t start = xml.find(open);
  if (start == std::string::npos) {
    return {};
  }
  const size_t valueStart = xml.find('>', start);
  if (valueStart == std::string::npos) {
    return {};
  }
  const std::string close = "</" + tag + ">";
  const size_t end = xml.find(close, valueStart + 1);
  if (end == std::string::npos) {
    return {};
  }
  return xml.substr(valueStart + 1, end - valueStart - 1);
}

std::vector<uint8_t> decodeBase64(const std::string& text) {
  const std::string alphabet =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::vector<uint8_t> out;
  int value = 0;
  int bits = -8;
  for (const char ch : text) {
    if (ch == '=') {
      break;
    }
    const size_t index = alphabet.find(ch);
    if (index == std::string::npos) {
      continue;
    }
    value = (value << 6) | static_cast<int>(index);
    bits += 6;
    if (bits >= 0) {
      out.push_back(static_cast<uint8_t>((value >> bits) & 0xFF));
      bits -= 8;
    }
  }
  return out;
}

std::string utf16ToUtf8(const std::vector<uint8_t>& bytes) {
  if (bytes.size() < 2 || bytes[0] != '<' || bytes[1] != 0) {
    return {};
  }
  std::wstring wide;
  wide.reserve(bytes.size() / 2);
  for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
    wide.push_back(static_cast<wchar_t>(bytes[i] | (bytes[i + 1] << 8)));
  }
  if (wide.empty()) {
    return {};
  }
  const int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
      static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  std::string utf8(static_cast<size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
      utf8.data(), length, nullptr, nullptr);
  return utf8;
}

} // namespace
namespace {

std::wstring toWide(const std::string& text) {
  if (text.empty()) {
    return {};
  }
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
      nullptr, 0);
  std::wstring wide(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
  return wide;
}

struct InternetHandle {
  HINTERNET handle = nullptr;
  InternetHandle() = default;
  explicit InternetHandle(HINTERNET value) : handle(value) {}
  ~InternetHandle() {
    if (handle != nullptr) {
      WinHttpCloseHandle(handle);
    }
  }
  InternetHandle(const InternetHandle&) = delete;
  InternetHandle& operator=(const InternetHandle&) = delete;
  InternetHandle(InternetHandle&& other) noexcept : handle(other.handle) { other.handle = nullptr; }
  InternetHandle& operator=(InternetHandle&& other) noexcept {
    if (this != &other) {
      if (handle != nullptr) {
        WinHttpCloseHandle(handle);
      }
      handle = other.handle;
      other.handle = nullptr;
    }
    return *this;
  }
  [[nodiscard]] bool valid() const { return handle != nullptr; }
};

} // namespace

WinHttpDrmLicenseCallback::WinHttpDrmLicenseCallback(std::string userAgent,
    std::string contentType)
    : userAgent_(std::move(userAgent)), contentType_(std::move(contentType)) {}

std::vector<uint8_t> WinHttpDrmLicenseCallback::requestLicense(const std::string& keySystem,
    const std::vector<uint8_t>& challenge, const std::string& url) {
  static_cast<void>(keySystem);
  const std::string& target = url.empty() ? defaultUrl_ : url;
  if (target.empty() || challenge.empty()) {
    return {};
  }
  std::vector<uint8_t> body = challenge;
  std::string requestContentType = contentType_;
  std::string soapAction;
  const std::string keyMessage = utf16ToUtf8(challenge);
  if (!keyMessage.empty()) {
    const std::string encoded = extractTag(keyMessage, "Challenge");
    const std::vector<uint8_t> decoded = decodeBase64(encoded);
    if (!decoded.empty()) {
      body = decoded;
    }
    const std::string headers = extractTag(keyMessage, "HttpHeaders");
    size_t position = 0;
    while (true) {
      const size_t nameStart = headers.find("<name>", position);
      if (nameStart == std::string::npos) {
        break;
      }
      const size_t nameEnd = headers.find("</name>", nameStart);
      const size_t valueStart = headers.find("<value>", nameEnd);
      if (nameEnd == std::string::npos || valueStart == std::string::npos) {
        break;
      }
      const size_t valueEnd = headers.find("</value>", valueStart);
      if (valueEnd == std::string::npos) {
        break;
      }
      const std::string name = headers.substr(nameStart + 6, nameEnd - nameStart - 6);
      const std::string value = headers.substr(valueStart + 7, valueEnd - valueStart - 7);
      if (name == "Content-Type") {
        requestContentType = value;
      } else if (name == "SOAPAction") {
        soapAction = value;
      }
      position = valueEnd + 8;
    }
  }
  const std::wstring wideUrl = toWide(target);
  URL_COMPONENTS components{};
  components.dwStructSize = sizeof(components);
  components.dwHostNameLength = static_cast<DWORD>(-1);
  components.dwUrlPathLength = static_cast<DWORD>(-1);
  components.dwExtraInfoLength = static_cast<DWORD>(-1);
  if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &components)) {
    return {};
  }
  const std::wstring host(components.lpszHostName, components.dwHostNameLength);
  std::wstring path(components.lpszUrlPath, components.dwUrlPathLength);
  if (components.dwExtraInfoLength > 0) {
    path.append(components.lpszExtraInfo, components.dwExtraInfoLength);
  }
  if (path.empty()) {
    path = L"/";
  }

  InternetHandle session(WinHttpOpen(toWide(userAgent_).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
  if (!session.valid()) {
    return {};
  }
  WinHttpSetTimeouts(session.handle, timeoutMs_, timeoutMs_, timeoutMs_, timeoutMs_);
  InternetHandle connection(WinHttpConnect(session.handle, host.c_str(), components.nPort, 0));
  if (!connection.valid()) {
    return {};
  }
  const DWORD flags = components.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
  InternetHandle request(WinHttpOpenRequest(connection.handle, L"POST", path.c_str(), nullptr,
      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
  if (!request.valid()) {
    return {};
  }
  std::wstring headers = L"Content-Type: " + toWide(requestContentType) + L"\r\n";
  if (!soapAction.empty()) {
    headers += L"SOAPAction: " + toWide(soapAction) + L"\r\n";
  }
  if (!WinHttpSendRequest(request.handle, headers.c_str(), static_cast<DWORD>(-1L),
          body.data(), static_cast<DWORD>(body.size()),
          static_cast<DWORD>(body.size()), 0)) {
    return {};
  }
  if (!WinHttpReceiveResponse(request.handle, nullptr)) {
    return {};
  }
  DWORD status = 0;
  DWORD statusSize = sizeof(status);
  if (!WinHttpQueryHeaders(request.handle,
          WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
          &status, &statusSize, WINHTTP_NO_HEADER_INDEX) ||
      status < 200 || status >= 300) {
    return {};
  }

  std::vector<uint8_t> response;
  for (;;) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(request.handle, &available)) {
      return {};
    }
    if (available == 0) {
      break;
    }
    const size_t offset = response.size();
    response.resize(offset + available);
    DWORD read = 0;
    if (!WinHttpReadData(request.handle, response.data() + offset, available, &read)) {
      return {};
    }
    response.resize(offset + read);
    if (read == 0) {
      break;
    }
  }
  return response;
}

} // namespace coral