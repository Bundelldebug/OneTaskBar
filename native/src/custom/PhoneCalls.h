#pragma once
#include <string>

namespace otb::custom::phone_calls {
enum class Client { None, PhoneLink, Samsung };
Client Identify(const std::wstring& source);
const wchar_t* AppId(Client client);
}  // namespace otb::custom::phone_calls
