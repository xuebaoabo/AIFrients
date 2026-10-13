#include "chat/DeepSeekBalanceClient.h"
#include "platform/windows/ProcessIsolationPolicy.h"

#include "chat/DialogueCredentialStore.h"
#include "memory/MemoryJson.h"

#include <Windows.h>
#include <winhttp.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace
{
constexpr wchar_t HostName[] = L"api.deepseek.com";
constexpr wchar_t RequestPath[] = L"/user/balance";
constexpr wchar_t AcceptHeader[] = L"Accept: application/json\r\n";
constexpr std::size_t MaximumResponseBytes = 1024 * 1024;

class WinHttpHandle final
{
public:
    explicit WinHttpHandle(HINTERNET handle = nullptr) noexcept : handle_(handle) {}
    ~WinHttpHandle() { if (handle_ != nullptr) WinHttpCloseHandle(handle_); }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    [[nodiscard]] HINTERNET Get() const noexcept { return handle_; }
    [[nodiscard]] explicit operator bool() const noexcept { return handle_ != nullptr; }
private:
    HINTERNET handle_ = nullptr;
};

class SecureWideString final
{
public:
    explicit SecureWideString(std::wstring value) noexcept : value_(std::move(value)) {}
    ~SecureWideString()
    {
        if (!value_.empty())
        {
            SecureZeroMemory(value_.data(), value_.size() * sizeof(wchar_t));
        }
    }
    [[nodiscard]] const wchar_t* Data() const noexcept { return value_.c_str(); }
    [[nodiscard]] DWORD Size() const noexcept { return static_cast<DWORD>(value_.size()); }
    void Append(std::wstring_view value) { value_.append(value); }
private:
    std::wstring value_;
};

std::string ReadBody(HINTERNET request)
{
    std::string body;
    while (true)
    {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available))
        {
            throw 1;
        }
        if (available == 0)
        {
            return body;
        }
        if (body.size() + available > MaximumResponseBytes)
        {
            throw 1;
        }
        const std::size_t offset = body.size();
        body.resize(offset + available);
        DWORD read = 0;
        if (!WinHttpReadData(request, body.data() + offset, available, &read))
        {
            throw 1;
        }
        if (read == 0)
        {
            throw 1;
        }
        body.resize(offset + read);
    }
}

bool IsSafeAmount(std::string_view value) noexcept
{
    return !value.empty() && value.size() <= 64
        && std::all_of(value.begin(), value.end(), [](char character)
        {
            return (character >= '0' && character <= '9')
                || character == '.' || character == '-';
        });
}

DeepSeekBalanceResult ParseResult(std::string_view body)
{
    const MemoryJson::Value root = MemoryJson::Parse(body);
    const MemoryJson::Value* available = root.FindMember("is_available");
    const MemoryJson::Value* infos = root.FindMember("balance_infos");
    if (root.type != MemoryJson::ValueType::Object
        || available == nullptr || available->type != MemoryJson::ValueType::Boolean
        || infos == nullptr || infos->type != MemoryJson::ValueType::Array)
    {
        throw 1;
    }
    DeepSeekBalanceResult result;
    result.status = DeepSeekBalanceQueryStatus::Success;
    result.isAvailable = available->booleanValue;
    for (const MemoryJson::Value& item : infos->values)
    {
        if (item.type != MemoryJson::ValueType::Object)
        {
            continue;
        }
        const MemoryJson::Value* currency = item.FindMember("currency");
        const MemoryJson::Value* total = item.FindMember("total_balance");
        const MemoryJson::Value* granted = item.FindMember("granted_balance");
        const MemoryJson::Value* toppedUp = item.FindMember("topped_up_balance");
        if (currency == nullptr || currency->type != MemoryJson::ValueType::String
            || total == nullptr || total->type != MemoryJson::ValueType::String
            || granted == nullptr || granted->type != MemoryJson::ValueType::String
            || toppedUp == nullptr || toppedUp->type != MemoryJson::ValueType::String
            || currency->stringValue.empty() || currency->stringValue.size() > 8
            || !IsSafeAmount(total->stringValue)
            || !IsSafeAmount(granted->stringValue)
            || !IsSafeAmount(toppedUp->stringValue))
        {
            continue;
        }
        result.balances.push_back(DeepSeekBalanceInfo{
            MemoryJson::Utf8ToWide(currency->stringValue),
            MemoryJson::Utf8ToWide(total->stringValue),
            MemoryJson::Utf8ToWide(granted->stringValue),
            MemoryJson::Utf8ToWide(toppedUp->stringValue)});
    }
    return result;
}
}

DeepSeekBalanceResult DeepSeekBalanceClient::Query() noexcept
{
    if (aifriends::platform::IsProcessIsolated())
        return DeepSeekBalanceResult{DeepSeekBalanceQueryStatus::NetworkError};
    try
    {
        std::optional<std::wstring> storedKey =
            DialogueCredentialStore::ReadDeepSeekApiKey();
        if (!storedKey || storedKey->empty())
        {
            return DeepSeekBalanceResult{
                DeepSeekBalanceQueryStatus::MissingCredential};
        }
        SecureWideString key(std::move(*storedKey));
        if (!storedKey->empty())
        {
            SecureZeroMemory(
                storedKey->data(), storedKey->size() * sizeof(wchar_t));
        }
        storedKey.reset();

        WinHttpHandle session(WinHttpOpen(
            L"AIFriendsNext/BalanceV1",
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0));
        if (!session || !WinHttpSetTimeouts(session.Get(), 5000, 5000, 10000, 30000))
        {
            return DeepSeekBalanceResult{
                DeepSeekBalanceQueryStatus::NetworkError};
        }
        WinHttpHandle connection(WinHttpConnect(
            session.Get(), HostName, INTERNET_DEFAULT_HTTPS_PORT, 0));
        if (!connection)
        {
            return DeepSeekBalanceResult{
                DeepSeekBalanceQueryStatus::NetworkError};
        }
        WinHttpHandle request(WinHttpOpenRequest(
            connection.Get(), L"GET", RequestPath, nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE));
        if (!request)
        {
            return DeepSeekBalanceResult{
                DeepSeekBalanceQueryStatus::NetworkError};
        }
        SecureWideString authorization(L"Authorization: Bearer ");
        authorization.Append(key.Data());
        authorization.Append(L"\r\n");
        if (!WinHttpAddRequestHeaders(
                request.Get(), authorization.Data(), authorization.Size(),
                WINHTTP_ADDREQ_FLAG_ADD)
            || !WinHttpSendRequest(
                request.Get(), AcceptHeader, static_cast<DWORD>(-1L),
                WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
            || !WinHttpReceiveResponse(request.Get(), nullptr))
        {
            return DeepSeekBalanceResult{
                DeepSeekBalanceQueryStatus::NetworkError};
        }
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        if (!WinHttpQueryHeaders(
                request.Get(),
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize,
                WINHTTP_NO_HEADER_INDEX))
        {
            return DeepSeekBalanceResult{
                DeepSeekBalanceQueryStatus::NetworkError};
        }
        const std::string body = ReadBody(request.Get());
        if (statusCode < 200 || statusCode >= 300)
        {
            DeepSeekBalanceResult result;
            result.status = DeepSeekBalanceQueryStatus::HttpError;
            result.httpStatus = statusCode <= static_cast<DWORD>(
                std::numeric_limits<int>::max())
                ? static_cast<int>(statusCode) : 0;
            return result;
        }
        DeepSeekBalanceResult result = ParseResult(body);
        result.httpStatus = static_cast<int>(statusCode);
        return result;
    }
    catch (...)
    {
        return DeepSeekBalanceResult{
            DeepSeekBalanceQueryStatus::InvalidResponse};
    }
}
