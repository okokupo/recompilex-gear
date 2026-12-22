#include "prx/EOSSDK-PS5-Shipping/include/Api.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>

static void Require(bool value) { if (!value) std::abort(); }

int main() {
    Require(EOS_Initialize() == 0);
    void* platform = EOS_Platform_Create();
    Require(platform != nullptr);
    Require(EOS_Platform_GetAuthInterface() != nullptr);
    Require(EOS_Platform_GetConnectInterface() != nullptr);
    Require(EOS_Platform_GetLobbyInterface() != nullptr);
    Require(EOS_Platform_GetSessionsInterface() != nullptr);
    Require(EOS_Platform_GetAchievementsInterface() != nullptr);
    Require(EOS_Platform_GetRTCInterface() != nullptr);
    EOS_Platform_Tick();
    Require(EOS_Auth_GetLoggedInAccountsCount() == 0);
    Require(EOS_Auth_GetLoggedInAccountByIndex() == 0);
    Require(EOS_Auth_GetLoginStatus() == 0);
    Require(EOS_Auth_AddNotifyLoginStatusChanged() == 0);
    EOS_Auth_Login();
    EOS_Connect_Login();
    Require(EOS_Connect_GetLoggedInUsersCount() == 0);
    Require(EOS_Connect_GetLoggedInUserByIndex() == 0);
    Require(EOS_Friends_GetFriendsCount() == 0);
    Require(EOS_Friends_GetFriendAtIndex() == 0);
    Require(EOS_Friends_GetStatus() == 0);
    Require(EOS_EpicAccountId_IsValid() == 0);
    Require(EOS_ProductUserId_IsValid() == 0);
    Require(EOS_EpicAccountId_FromString() == 0);
    Require(EOS_Lobby_CreateLobbySearch() == 1);
    EOS_Lobby_CreateLobby();
    EOS_Lobby_JoinLobby();
    Require(EOS_LobbyDetails_GetLobbyOwner() == 0);
    Require(EOS_LobbyDetails_GetMemberByIndex() == 0);
    Require(EOS_RTC_GetAudioInterface() == nullptr);
    Require(EOS_RTCAudio_GetAudioInputDevicesCount() == 0);
    Require(EOS_RTCAudio_GetAudioInputDeviceByIndex() == nullptr);
    Require(EOS_Ecom_GetOfferCount() == 0);
    Require(EOS_Achievements_GetAchievementDefinitionCount() == 0);
    EOS_Achievements_UnlockAchievements();
    Require(EOS_PlayerDataStorage_ReadFile() == nullptr);
    Require(EOS_EResult_IsOperationComplete() == 1);
    Require(std::strcmp(EOS_EResult_ToString(0), "EOS_Success") == 0);
    Require(std::strcmp(EOS_EResult_ToString(1), "EOS_NoConnection") == 0);
    Require(std::strcmp(EOS_EResult_ToString(14), "EOS_UnexpectedError") == 0);
    EOS_Platform_Release();
    Require(EOS_Shutdown() == 0);
    return 0;
}
