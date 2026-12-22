#include "prx/EOSSDK-PS5-Shipping/include/Api.hpp"
#include "prx/libc/include/General.hpp"

static constexpr int EOS_SUCCESS = 0;
static constexpr int EOS_NO_CONNECTION = 1;
static constexpr int EOS_TRUE = 1;

static char eosPlatformHandle;
static char eosInterfaceHandle;

std::uint32_t APS5_VABI EOS_Achievements_AddNotifyAchievementsUnlockedV2(void) {
    return 0;
}
int APS5_VABI EOS_Achievements_CopyAchievementDefinitionByIndex(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Achievements_CopyAchievementDefinitionV2ByIndex(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Achievements_CopyPlayerAchievementByIndex(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_Achievements_GetAchievementDefinitionCount(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Achievements_GetPlayerAchievementCount(void) {
    return 0;
}
void APS5_VABI EOS_Achievements_QueryDefinitions(void) {}
void APS5_VABI EOS_Achievements_QueryPlayerAchievements(void) {}
void APS5_VABI EOS_Achievements_RemoveNotifyAchievementsUnlocked(void) {}
void APS5_VABI EOS_Achievements_UnlockAchievements(void) {}

void APS5_VABI EOS_Achievements_DefinitionV2_Release(void) {}
void APS5_VABI EOS_Achievements_PlayerAchievement_Release(void) {}

std::uint32_t APS5_VABI EOS_Auth_AddNotifyLoginStatusChanged(void) {
    return 0;
}
int APS5_VABI EOS_Auth_CopyIdToken(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Auth_CopyUserAuthToken(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Auth_DeletePersistentAuth(void) {}
std::uint64_t APS5_VABI EOS_Auth_GetLoggedInAccountByIndex(void) {
    return 0;
}
std::int32_t APS5_VABI EOS_Auth_GetLoggedInAccountsCount(void) {
    return 0;
}
int APS5_VABI EOS_Auth_GetLoginStatus(void) {
    return 0;
}
void APS5_VABI EOS_Auth_LinkAccount(void) {}
void APS5_VABI EOS_Auth_Login(void) {}
void APS5_VABI EOS_Auth_Logout(void) {}
void APS5_VABI EOS_Auth_RemoveNotifyLoginStatusChanged(void) {}

void APS5_VABI EOS_Auth_IdToken_Release(void) {}
void APS5_VABI EOS_Auth_Token_Release(void) {}

int APS5_VABI EOS_ByteArray_ToString(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_EResult_IsOperationComplete(void) {
    return EOS_TRUE;
}
const char* APS5_VABI EOS_EResult_ToString(int result) {
    if (result == EOS_SUCCESS) {
        return "EOS_Success";
    }
    if (result == EOS_NO_CONNECTION) {
        return "EOS_NoConnection";
    }
    return "EOS_UnexpectedError";
}
std::uint64_t APS5_VABI EOS_EpicAccountId_FromString(void) {
    return 0;
}
int APS5_VABI EOS_EpicAccountId_IsValid(void) {
    return 0;
}
int APS5_VABI EOS_EpicAccountId_ToString(void) {
    return EOS_NO_CONNECTION;
}
std::uint64_t APS5_VABI EOS_ProductUserId_FromString(void) {
    return 0;
}
int APS5_VABI EOS_ProductUserId_IsValid(void) {
    return 0;
}
int APS5_VABI EOS_ProductUserId_ToString(void) {
    return EOS_NO_CONNECTION;
}

std::uint32_t APS5_VABI EOS_Connect_AddNotifyAuthExpiration(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Connect_AddNotifyLoginStatusChanged(void) {
    return 0;
}
int APS5_VABI EOS_Connect_CopyProductUserExternalAccountByIndex(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Connect_CreateUser(void) {}
std::uint64_t APS5_VABI EOS_Connect_GetExternalAccountMapping(void) {
    return 0;
}
std::uint64_t APS5_VABI EOS_Connect_GetLoggedInUserByIndex(void) {
    return 0;
}
std::int32_t APS5_VABI EOS_Connect_GetLoggedInUsersCount(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Connect_GetProductUserExternalAccountCount(void) {
    return 0;
}
int APS5_VABI EOS_Connect_GetProductUserIdMapping(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Connect_Login(void) {}
void APS5_VABI EOS_Connect_QueryExternalAccountMappings(void) {}
void APS5_VABI EOS_Connect_QueryProductUserIdMappings(void) {}
void APS5_VABI EOS_Connect_RemoveNotifyAuthExpiration(void) {}
void APS5_VABI EOS_Connect_RemoveNotifyLoginStatusChanged(void) {}

void APS5_VABI EOS_Connect_ExternalAccountInfo_Release(void) {}

void APS5_VABI EOS_Ecom_Checkout(void) {}
int APS5_VABI EOS_Ecom_CopyEntitlementByIndex(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Ecom_CopyOfferByIndex(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Ecom_CopyTransactionById(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_Ecom_GetEntitlementsCount(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Ecom_GetOfferCount(void) {
    return 0;
}
void APS5_VABI EOS_Ecom_QueryEntitlements(void) {}
void APS5_VABI EOS_Ecom_QueryOffers(void) {}
void APS5_VABI EOS_Ecom_QueryOwnershipToken(void) {}
void APS5_VABI EOS_Ecom_RedeemEntitlements(void) {}
int APS5_VABI EOS_Ecom_Transaction_CopyEntitlementByIndex(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_Ecom_Transaction_GetEntitlementsCount(void) {
    return 0;
}

void APS5_VABI EOS_Ecom_CatalogOffer_Release(void) {}
void APS5_VABI EOS_Ecom_Entitlement_Release(void) {}
void APS5_VABI EOS_Ecom_Transaction_Release(void) {}

void APS5_VABI EOS_Friends_AcceptInvite(void) {}
std::uint32_t APS5_VABI EOS_Friends_AddNotifyFriendsUpdate(void) {
    return 0;
}
std::uint64_t APS5_VABI EOS_Friends_GetFriendAtIndex(void) {
    return 0;
}
std::int32_t APS5_VABI EOS_Friends_GetFriendsCount(void) {
    return 0;
}
int APS5_VABI EOS_Friends_GetStatus(void) {
    return 0;
}
void APS5_VABI EOS_Friends_QueryFriends(void) {}
void APS5_VABI EOS_Friends_RejectInvite(void) {}
void APS5_VABI EOS_Friends_RemoveNotifyFriendsUpdate(void) {}
void APS5_VABI EOS_Friends_SendInvite(void) {}

int APS5_VABI EOS_Initialize(void) {
    return EOS_SUCCESS;
}
void* APS5_VABI EOS_Platform_Create(void) {
    return &eosPlatformHandle;
}
void APS5_VABI EOS_Platform_Release(void) {}
int APS5_VABI EOS_Shutdown(void) {
    return EOS_SUCCESS;
}

int APS5_VABI EOS_IntegratedPlatformOptionsContainer_Add(void) {
    return EOS_NO_CONNECTION;
}

void APS5_VABI EOS_IntegratedPlatformOptionsContainer_Release(void) {}
int APS5_VABI EOS_IntegratedPlatform_CreateIntegratedPlatformOptionsContainer(void) {
    return EOS_NO_CONNECTION;
}

int APS5_VABI EOS_Leaderboards_CopyLeaderboardRecordByIndex(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Leaderboards_CopyLeaderboardRecordByUserId(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Leaderboards_CopyLeaderboardUserScoreByUserId(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_Leaderboards_GetLeaderboardRecordCount(void) {
    return 0;
}
void APS5_VABI EOS_Leaderboards_QueryLeaderboardRanks(void) {}
void APS5_VABI EOS_Leaderboards_QueryLeaderboardUserScores(void) {}

void APS5_VABI EOS_Leaderboards_LeaderboardRecord_Release(void) {}
void APS5_VABI EOS_Leaderboards_LeaderboardUserScore_Release(void) {}

int APS5_VABI EOS_LobbyDetails_CopyAttributeByIndex(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbyDetails_CopyInfo(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbyDetails_CopyMemberAttributeByIndex(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_LobbyDetails_GetAttributeCount(void) {
    return 0;
}
std::uint64_t APS5_VABI EOS_LobbyDetails_GetLobbyOwner(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_LobbyDetails_GetMemberAttributeCount(void) {
    return 0;
}
std::uint64_t APS5_VABI EOS_LobbyDetails_GetMemberByIndex(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_LobbyDetails_GetMemberCount(void) {
    return 0;
}
int APS5_VABI EOS_LobbyModification_AddAttribute(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbyModification_AddMemberAttribute(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbyModification_RemoveAttribute(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbyModification_RemoveMemberAttribute(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbyModification_SetMaxMembers(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbyModification_SetPermissionLevel(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbySearch_CopySearchResultByIndex(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_LobbySearch_Find(void) {}
std::uint32_t APS5_VABI EOS_LobbySearch_GetSearchResultCount(void) {
    return 0;
}
int APS5_VABI EOS_LobbySearch_SetLobbyId(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbySearch_SetParameter(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_LobbySearch_SetTargetUserId(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_Lobby_AddNotifyJoinLobbyAccepted(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Lobby_AddNotifyLobbyInviteAccepted(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Lobby_AddNotifyLobbyInviteReceived(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Lobby_AddNotifyLobbyMemberStatusReceived(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Lobby_AddNotifyLobbyMemberUpdateReceived(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Lobby_AddNotifyLobbyUpdateReceived(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Lobby_AddNotifyRTCRoomConnectionChanged(void) {
    return 0;
}
int APS5_VABI EOS_Lobby_CopyLobbyDetailsHandle(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Lobby_CopyLobbyDetailsHandleByInviteId(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Lobby_CopyLobbyDetailsHandleByUiEventId(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Lobby_CreateLobby(void) {}
int APS5_VABI EOS_Lobby_CreateLobbySearch(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Lobby_DestroyLobby(void) {}
int APS5_VABI EOS_Lobby_GetRTCRoomName(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Lobby_IsRTCRoomConnected(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Lobby_JoinLobby(void) {}
void APS5_VABI EOS_Lobby_KickMember(void) {}
void APS5_VABI EOS_Lobby_LeaveLobby(void) {}
void APS5_VABI EOS_Lobby_PromoteMember(void) {}
void APS5_VABI EOS_Lobby_RejectInvite(void) {}
void APS5_VABI EOS_Lobby_RemoveNotifyJoinLobbyAccepted(void) {}
void APS5_VABI EOS_Lobby_RemoveNotifyLobbyInviteAccepted(void) {}
void APS5_VABI EOS_Lobby_RemoveNotifyLobbyInviteReceived(void) {}
void APS5_VABI EOS_Lobby_RemoveNotifyLobbyMemberStatusReceived(void) {}
void APS5_VABI EOS_Lobby_RemoveNotifyLobbyMemberUpdateReceived(void) {}
void APS5_VABI EOS_Lobby_RemoveNotifyLobbyUpdateReceived(void) {}
void APS5_VABI EOS_Lobby_RemoveNotifyRTCRoomConnectionChanged(void) {}
void APS5_VABI EOS_Lobby_SendInvite(void) {}
void APS5_VABI EOS_Lobby_UpdateLobby(void) {}
int APS5_VABI EOS_Lobby_UpdateLobbyModification(void) {
    return EOS_NO_CONNECTION;
}

void APS5_VABI EOS_LobbyDetails_Info_Release(void) {}
void APS5_VABI EOS_LobbyDetails_Release(void) {}
void APS5_VABI EOS_LobbyModification_Release(void) {}
void APS5_VABI EOS_LobbySearch_Release(void) {}
void APS5_VABI EOS_Lobby_Attribute_Release(void) {}

int APS5_VABI EOS_Metrics_BeginPlayerSession(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Metrics_EndPlayerSession(void) {
    return EOS_NO_CONNECTION;
}

int APS5_VABI EOS_P2P_AcceptConnection(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_P2P_AddNotifyPeerConnectionClosed(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_P2P_AddNotifyPeerConnectionRequest(void) {
    return 0;
}
int APS5_VABI EOS_P2P_CloseConnection(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_P2P_CloseConnections(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_P2P_GetNextReceivedPacketSize(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_P2P_ReceivePacket(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_P2P_RemoveNotifyPeerConnectionClosed(void) {}
void APS5_VABI EOS_P2P_RemoveNotifyPeerConnectionRequest(void) {}
int APS5_VABI EOS_P2P_SendPacket(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_P2P_SetRelayControl(void) {
    return EOS_NO_CONNECTION;
}

int APS5_VABI EOS_PlayerDataStorageFileTransferRequest_CancelRequest(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_PlayerDataStorage_CopyFileMetadataAtIndex(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_PlayerDataStorage_DeleteFile(void) {}
void APS5_VABI EOS_PlayerDataStorage_DuplicateFile(void) {}
int APS5_VABI EOS_PlayerDataStorage_GetFileMetadataCount(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_PlayerDataStorage_QueryFileList(void) {}
void* APS5_VABI EOS_PlayerDataStorage_ReadFile(void) {
    return nullptr;
}
void* APS5_VABI EOS_PlayerDataStorage_WriteFile(void) {
    return nullptr;
}

void APS5_VABI EOS_PlayerDataStorageFileTransferRequest_Release(void) {}
void APS5_VABI EOS_PlayerDataStorage_FileMetadata_Release(void) {}

int APS5_VABI EOS_PresenceModification_DeleteData(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_PresenceModification_SetData(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_PresenceModification_SetRawRichText(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_PresenceModification_SetStatus(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_Presence_AddNotifyOnPresenceChanged(void) {
    return 0;
}
int APS5_VABI EOS_Presence_CopyPresence(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Presence_CreatePresenceModification(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Presence_HasPresence(void) {
    return 0;
}
void APS5_VABI EOS_Presence_QueryPresence(void) {}
void APS5_VABI EOS_Presence_RemoveNotifyOnPresenceChanged(void) {}
void APS5_VABI EOS_Presence_SetPresence(void) {}

void APS5_VABI EOS_PresenceModification_Release(void) {}
void APS5_VABI EOS_Presence_Info_Release(void) {}

std::uint32_t APS5_VABI EOS_RTC_AddNotifyDisconnected(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_RTC_AddNotifyParticipantStatusChanged(void) {
    return 0;
}
void APS5_VABI EOS_RTC_BlockParticipant(void) {}
void* APS5_VABI EOS_RTC_GetAudioInterface(void) {
    return nullptr;
}
void APS5_VABI EOS_RTC_JoinRoom(void) {}
void APS5_VABI EOS_RTC_LeaveRoom(void) {}
void APS5_VABI EOS_RTC_RemoveNotifyDisconnected(void) {}
void APS5_VABI EOS_RTC_RemoveNotifyParticipantStatusChanged(void) {}

std::uint32_t APS5_VABI EOS_RTCAudio_AddNotifyAudioBeforeRender(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_RTCAudio_AddNotifyAudioBeforeSend(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_RTCAudio_AddNotifyAudioDevicesChanged(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_RTCAudio_AddNotifyAudioInputState(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_RTCAudio_AddNotifyParticipantUpdated(void) {
    return 0;
}
const void* APS5_VABI EOS_RTCAudio_GetAudioInputDeviceByIndex(void) {
    return nullptr;
}
std::uint32_t APS5_VABI EOS_RTCAudio_GetAudioInputDevicesCount(void) {
    return 0;
}
const void* APS5_VABI EOS_RTCAudio_GetAudioOutputDeviceByIndex(void) {
    return nullptr;
}
std::uint32_t APS5_VABI EOS_RTCAudio_GetAudioOutputDevicesCount(void) {
    return 0;
}
int APS5_VABI EOS_RTCAudio_RegisterPlatformAudioUser(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_RTCAudio_RemoveNotifyAudioBeforeRender(void) {}
void APS5_VABI EOS_RTCAudio_RemoveNotifyAudioBeforeSend(void) {}
void APS5_VABI EOS_RTCAudio_RemoveNotifyAudioDevicesChanged(void) {}
void APS5_VABI EOS_RTCAudio_RemoveNotifyAudioInputState(void) {}
void APS5_VABI EOS_RTCAudio_RemoveNotifyParticipantUpdated(void) {}
int APS5_VABI EOS_RTCAudio_SetAudioInputSettings(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_RTCAudio_SetAudioOutputSettings(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_RTCAudio_UnregisterPlatformAudioUser(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_RTCAudio_UpdateParticipantVolume(void) {}
void APS5_VABI EOS_RTCAudio_UpdateReceiving(void) {}
void APS5_VABI EOS_RTCAudio_UpdateSending(void) {}

void* APS5_VABI EOS_Platform_GetAchievementsInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetAuthInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetConnectInterface(void) {
    return &eosInterfaceHandle;
}
int APS5_VABI EOS_Platform_GetDesktopCrossplayStatus(void) {
    return EOS_NO_CONNECTION;
}
void* APS5_VABI EOS_Platform_GetEcomInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetFriendsInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetLeaderboardsInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetLobbyInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetMetricsInterface(void) {
    return &eosInterfaceHandle;
}
int APS5_VABI EOS_Platform_GetOverrideCountryCode(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Platform_GetOverrideLocaleCode(void) {
    return EOS_NO_CONNECTION;
}
void* APS5_VABI EOS_Platform_GetP2PInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetPlayerDataStorageInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetPresenceInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetRTCInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetSessionsInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetStatsInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetTitleStorageInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetUIInterface(void) {
    return &eosInterfaceHandle;
}
void* APS5_VABI EOS_Platform_GetUserInfoInterface(void) {
    return &eosInterfaceHandle;
}
int APS5_VABI EOS_Platform_SetApplicationStatus(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Platform_SetNetworkStatus(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Platform_Tick(void) {}

int APS5_VABI EOS_ActiveSession_CopyInfo(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionDetails_CopyInfo(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionDetails_CopySessionAttributeByIndex(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_SessionDetails_GetSessionAttributeCount(void) {
    return 0;
}
int APS5_VABI EOS_SessionModification_AddAttribute(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionModification_RemoveAttribute(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionModification_SetBucketId(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionModification_SetHostAddress(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionModification_SetInvitesAllowed(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionModification_SetJoinInProgressAllowed(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionModification_SetMaxPlayers(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionModification_SetPermissionLevel(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionSearch_CopySearchResultByIndex(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_SessionSearch_Find(void) {}
std::uint32_t APS5_VABI EOS_SessionSearch_GetSearchResultCount(void) {
    return 0;
}
int APS5_VABI EOS_SessionSearch_SetMaxResults(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionSearch_SetParameter(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionSearch_SetSessionId(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_SessionSearch_SetTargetUserId(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_Sessions_AddNotifyJoinSessionAccepted(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Sessions_AddNotifySessionInviteAccepted(void) {
    return 0;
}
std::uint32_t APS5_VABI EOS_Sessions_AddNotifySessionInviteReceived(void) {
    return 0;
}
int APS5_VABI EOS_Sessions_CopyActiveSessionHandle(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Sessions_CopySessionHandleByInviteId(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Sessions_CopySessionHandleByUiEventId(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Sessions_CreateSessionModification(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_Sessions_CreateSessionSearch(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Sessions_DestroySession(void) {}
void APS5_VABI EOS_Sessions_EndSession(void) {}
void APS5_VABI EOS_Sessions_JoinSession(void) {}
void APS5_VABI EOS_Sessions_RegisterPlayers(void) {}
void APS5_VABI EOS_Sessions_RejectInvite(void) {}
void APS5_VABI EOS_Sessions_RemoveNotifyJoinSessionAccepted(void) {}
void APS5_VABI EOS_Sessions_RemoveNotifySessionInviteAccepted(void) {}
void APS5_VABI EOS_Sessions_RemoveNotifySessionInviteReceived(void) {}
void APS5_VABI EOS_Sessions_SendInvite(void) {}
void APS5_VABI EOS_Sessions_StartSession(void) {}
void APS5_VABI EOS_Sessions_UnregisterPlayers(void) {}
void APS5_VABI EOS_Sessions_UpdateSession(void) {}
int APS5_VABI EOS_Sessions_UpdateSessionModification(void) {
    return EOS_NO_CONNECTION;
}

void APS5_VABI EOS_SessionDetails_Attribute_Release(void) {}
void APS5_VABI EOS_SessionDetails_Info_Release(void) {}
void APS5_VABI EOS_SessionDetails_Release(void) {}
void APS5_VABI EOS_SessionModification_Release(void) {}
void APS5_VABI EOS_SessionSearch_Release(void) {}

int APS5_VABI EOS_Stats_CopyStatByName(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_Stats_IngestStat(void) {}
void APS5_VABI EOS_Stats_QueryStats(void) {}

void APS5_VABI EOS_Stats_Stat_Release(void) {}

int APS5_VABI EOS_TitleStorage_CopyFileMetadataAtIndex(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_TitleStorage_DeleteCache(void) {
    return EOS_NO_CONNECTION;
}
std::uint32_t APS5_VABI EOS_TitleStorage_GetFileMetadataCount(void) {
    return 0;
}
void APS5_VABI EOS_TitleStorage_QueryFileList(void) {}
void* APS5_VABI EOS_TitleStorage_ReadFile(void) {
    return nullptr;
}

void APS5_VABI EOS_TitleStorageFileTransferRequest_Release(void) {}
void APS5_VABI EOS_TitleStorage_FileMetadata_Release(void) {}

std::uint32_t APS5_VABI EOS_UI_AddNotifyDisplaySettingsUpdated(void) {
    return 0;
}
int APS5_VABI EOS_UI_PrePresent(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_UI_RemoveNotifyDisplaySettingsUpdated(void) {}
int APS5_VABI EOS_UI_ReportInputState(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_UI_SetToggleFriendsButton(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_UI_ShowBlockPlayer(void) {}
void APS5_VABI EOS_UI_ShowFriends(void) {}

int APS5_VABI EOS_UserInfo_CopyBestDisplayName(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_UserInfo_CopyBestDisplayNameWithPlatform(void) {
    return EOS_NO_CONNECTION;
}
int APS5_VABI EOS_UserInfo_CopyUserInfo(void) {
    return EOS_NO_CONNECTION;
}
void APS5_VABI EOS_UserInfo_QueryUserInfo(void) {}
void APS5_VABI EOS_UserInfo_QueryUserInfoByDisplayName(void) {}

void APS5_VABI EOS_UserInfo_BestDisplayName_Release(void) {}
void APS5_VABI EOS_UserInfo_Release(void) {}

void APS5_VABI EOS_Achievements_Definition_Release(void) {}