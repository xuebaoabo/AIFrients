#include "chat/DialogueCredentialStore.h"
#include "platform/windows/ProcessIsolationPolicy.h"

#include <Windows.h>
#include <wincred.h>

#include <limits>

namespace
{
constexpr wchar_t DeepSeekCredentialTarget[] =
    L"AIFriendsNext.Dialogue.DeepSeek.ApiKey";
constexpr wchar_t DeepSeekCredentialUserName[] = L"DeepSeek API";

void ClearAndFreeCredential(PCREDENTIALW credential) noexcept
{
    if (credential == nullptr)
    {
        return;
    }
    if (credential->CredentialBlob != nullptr)
    {
        SecureZeroMemory(
            credential->CredentialBlob,
            credential->CredentialBlobSize);
    }
    CredFree(credential);
}
}

bool DialogueCredentialStore::HasDeepSeekApiKey() noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    PCREDENTIALW credential = nullptr;
    if (!CredReadW(
            DeepSeekCredentialTarget,
            CRED_TYPE_GENERIC,
            0,
            &credential))
    {
        return false;
    }
    const bool hasApiKey = credential->CredentialBlob != nullptr
        && credential->CredentialBlobSize > 0
        && credential->CredentialBlobSize % sizeof(wchar_t) == 0;
    ClearAndFreeCredential(credential);
    return hasApiKey;
}

std::optional<std::wstring> DialogueCredentialStore::ReadDeepSeekApiKey()
{
    if (aifriends::platform::IsProcessIsolated()) return std::nullopt;
    PCREDENTIALW credential = nullptr;
    if (!CredReadW(
            DeepSeekCredentialTarget,
            CRED_TYPE_GENERIC,
            0,
            &credential))
    {
        return std::nullopt;
    }

    std::optional<std::wstring> apiKey;
    if (credential->CredentialBlob != nullptr
        && credential->CredentialBlobSize > 0
        && credential->CredentialBlobSize % sizeof(wchar_t) == 0)
    {
        const auto* characters = reinterpret_cast<const wchar_t*>(
            credential->CredentialBlob);
        try
        {
            apiKey.emplace(
                characters,
                credential->CredentialBlobSize / sizeof(wchar_t));
        }
        catch (...)
        {
            ClearAndFreeCredential(credential);
            throw;
        }
    }
    ClearAndFreeCredential(credential);
    return apiKey;
}

bool DialogueCredentialStore::WriteDeepSeekApiKey(
    std::wstring_view apiKey) noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    if (apiKey.empty()
        || apiKey.size() > static_cast<std::size_t>(
            CRED_MAX_CREDENTIAL_BLOB_SIZE / sizeof(wchar_t))
        || apiKey.size() > static_cast<std::size_t>(
            std::numeric_limits<DWORD>::max() / sizeof(wchar_t)))
    {
        return false;
    }

    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = const_cast<wchar_t*>(DeepSeekCredentialTarget);
    credential.CredentialBlobSize = static_cast<DWORD>(
        apiKey.size() * sizeof(wchar_t));
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(
        const_cast<wchar_t*>(apiKey.data()));
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    credential.UserName = const_cast<wchar_t*>(DeepSeekCredentialUserName);
    return CredWriteW(&credential, 0) != FALSE;
}

bool DialogueCredentialStore::DeleteDeepSeekApiKey() noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    if (CredDeleteW(DeepSeekCredentialTarget, CRED_TYPE_GENERIC, 0))
    {
        return true;
    }
    return GetLastError() == ERROR_NOT_FOUND;
}
