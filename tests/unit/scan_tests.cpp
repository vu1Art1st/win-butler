#include "winbutler/shell/catalog.h"
#include "winbutler/shell/operations.h"
#include "winbutler/shell/snapshot_cache.h"
#include "manifest.h"
#include "registry.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>

namespace {

int Fail(const std::string& message) {
    std::cerr << "FAIL: " << message << '\n';
    return 1;
}

std::vector<BYTE> WideBytes(const std::wstring& value) {
    const auto* begin = reinterpret_cast<const BYTE*>(value.data());
    return std::vector<BYTE>(begin, begin + value.size() * sizeof(wchar_t));
}

constexpr wchar_t kBatchSmokePath[] =
    L"Software\\Classes\\*\\shell\\WinButler.CodexBatchSmoke";

int RunBatchSmoke() {
    using namespace winbutler::shell;
    struct Cleanup {
        ~Cleanup() {
            internal::DeleteRegistryTree(HKEY_CURRENT_USER, kBatchSmokePath);
        }
    } cleanup;

    internal::DeleteRegistryTree(HKEY_CURRENT_USER, kBatchSmokePath);
    HKEY key = nullptr;
    if (internal::CreateRegistryKey(HKEY_CURRENT_USER, kBatchSmokePath, &key) != ERROR_SUCCESS) {
        return Fail("batch smoke could not create the reversible test key");
    }
    if (key != nullptr) {
        RegCloseKey(key);
    }
    if (internal::WriteRegistryValue(
            HKEY_CURRENT_USER,
            kBatchSmokePath,
            L"MUIVerb",
            REG_SZ,
            WideBytes(L"Win-Butler batch smoke")) != ERROR_SUCCESS) {
        return Fail("batch smoke could not write the test menu label");
    }

    MenuItem item;
    item.stableId = "batch-smoke";
    item.displayName = "Win-Butler batch smoke";
    item.scene = MenuScene::File;
    item.kind = MenuItemKind::ShellVerb;
    item.category = MenuCategory::Classic;
    item.registrationView = RegistrationView::Native64;
    item.supportStatus = SupportStatus::Supported;
    item.hive = Hive::CurrentUser;
    item.registryPath = "HKCU\\" + ToUtf8(kBatchSmokePath);
    item.state = EffectiveState::Enabled;
    item.stateEvidence = "reversible local batch smoke key";
    item.capabilities.canEnable = true;
    item.capabilities.canDisable = true;
    item.capabilities.canInspect = true;

    ContextMenuOperationRequest request;
    request.kind = ContextMenuOperationKind::Disable;
    const ContextMenuChangePlan plan = PrepareContextMenuChange(item, request);
    if (!plan.allowed) {
        return Fail("batch smoke plan was rejected: " + plan.error);
    }
    const ContextMenuBatchResult applied = ApplyContextMenuChangeBatch({plan});
    if (!applied.ok || applied.manifestPath.empty()) {
        return Fail("batch smoke apply failed: " + applied.message);
    }
    if (!internal::ValueExists(HKEY_CURRENT_USER, kBatchSmokePath, L"LegacyDisable")) {
        return Fail("batch smoke did not write LegacyDisable");
    }
    const ContextMenuBatchResult undone = UndoContextMenuChangeBatch(applied.manifestPath);
    if (!undone.ok) {
        return Fail("batch smoke undo failed: " + undone.message);
    }
    if (internal::ValueExists(HKEY_CURRENT_USER, kBatchSmokePath, L"LegacyDisable")) {
        return Fail("batch smoke undo did not restore the original tree");
    }
    return 0;
}

}  // namespace

int main() {
    using namespace winbutler::shell;

    char* batchSmokeEnvironment = nullptr;
    std::size_t batchSmokeEnvironmentLength = 0;
    const bool runBatchSmoke =
        _dupenv_s(&batchSmokeEnvironment, &batchSmokeEnvironmentLength, "WINBUTLER_BATCH_SMOKE") == 0 &&
        batchSmokeEnvironment != nullptr;
    std::free(batchSmokeEnvironment);
    if (runBatchSmoke) {
        const int smokeResult = RunBatchSmoke();
        if (smokeResult != 0) {
            return smokeResult;
        }
    }

    if (SceneName(MenuScene::DirectoryBackground) != "DirectoryBackground") {
        return Fail("SceneName changed unexpectedly");
    }
    if (SceneName(MenuScene::SendTo) != "SendTo") {
        return Fail("additional scene names changed unexpectedly");
    }
    if (KindName(MenuItemKind::PackagedComCommand) != "PackagedComCommand") {
        return Fail("KindName changed unexpectedly");
    }
    if (StateName(EffectiveState::Disabled) != "Disabled") {
        return Fail("StateName changed unexpectedly");
    }
    if (CategoryName(MenuCategory::Modern) != "Modern") {
        return Fail("CategoryName changed unexpectedly");
    }
    if (SupportStatusName(SupportStatus::ReadOnly) != "ReadOnly") {
        return Fail("SupportStatusName changed unexpectedly");
    }
    if (ScanStatusName(ScanStatus::Partial) != "Partial") {
        return Fail("ScanStatusName changed unexpectedly");
    }
    if (ToUtf8(ToWide("win-butler")) != "win-butler") {
        return Fail("UTF-8 round trip failed");
    }

    const auto fixtureManifest =
        std::filesystem::path(WINBUTLER_SOURCE_DIR) / "fixtures" / "packaged-com" / "AppxManifest.xml";
    const auto manifest = winbutler::shell::internal::ParseContextMenuManifest(fixtureManifest.wstring());
    if (!manifest.parsed || !manifest.declaresContextMenus) {
        return Fail("fixture AppxManifest.xml did not declare file explorer context menus");
    }
    if (manifest.verbs.empty()) {
        return Fail("fixture AppxManifest.xml did not expose any context-menu verbs");
    }

    const ScanResult result = ScanReadOnly();
    if (result.elapsedMilliseconds > 15000) {
        return Fail("read-only scan exceeded the 15 second safety limit");
    }
    if (result.items.empty()) {
        return Fail("read-only scan returned no menu items");
    }

    std::set<std::string> kinds;
    std::set<std::string> ids;
    for (const MenuItem& item : result.items) {
        kinds.insert(KindName(item.kind));
        if (item.stableId.empty()) {
            return Fail("scan produced an empty stable id");
        }
        if (!ids.insert(item.stableId).second) {
            return Fail("scan produced a duplicate stable id: " + item.stableId);
        }
        if (item.registrationView != RegistrationView::FileSystem && item.registryPath.empty()) {
            return Fail("scan produced an item without a registry path");
        }
        if (item.category == MenuCategory::Unknown) {
            return Fail("scan produced an item without a menu category: " + item.stableId);
        }
        if (item.stateEvidence.empty()) {
            return Fail("scan produced an item without state evidence: " + item.stableId);
        }
        if (!item.capabilities.canInspect) {
            return Fail("read-only scan item cannot be inspected: " + item.stableId);
        }
        if (item.supportReason.empty()) {
            return Fail("scan produced an item without support guidance: " + item.stableId);
        }
    }

    if (kinds.find("ShellVerb") == kinds.end()) {
        return Fail("scan did not find any traditional shell verbs");
    }
    if (!result.capabilities.canScanReadOnly || !result.capabilities.canModifyItems ||
        !result.capabilities.canModifyCurrentUserItems || result.capabilities.canModifyMachineItems ||
        result.capabilities.canSwitchMenuStyle || result.capabilities.canRestartExplorer) {
        return Fail("phase-two capability matrix changed unexpectedly");
    }
    if (result.status == ScanStatus::Unknown) {
        return Fail("read-only scan did not report a completeness status");
    }
    if (result.featureMatrix.empty()) {
        return Fail("scan did not report a context-menu feature matrix");
    }

    std::string cacheError;
    const std::uint64_t fingerprint =
        ComputeContextMenuSnapshotFingerprint(&cacheError);
    if (fingerprint == 0) {
        return Fail("snapshot fingerprint was not produced");
    }
    if (!SaveContextMenuSnapshotCache(result, fingerprint, &cacheError)) {
        return Fail("snapshot cache save failed: " + cacheError);
    }
    ContextMenuSnapshotCache cache;
    if (!LoadContextMenuSnapshotCache(&cache, &cacheError)) {
        return Fail("snapshot cache load failed: " + cacheError);
    }
    if (cache.fingerprint != fingerprint || cache.snapshot.items.size() != result.items.size() ||
        cache.snapshot.featureMatrix.size() != result.featureMatrix.size()) {
        return Fail("snapshot cache round trip changed the scan contract");
    }

    std::cout << "PASS: items=" << result.items.size()
              << " packageCandidates=" << result.packageCandidates
              << " packagesWithContextMenus=" << result.packagesWithContextMenus
              << " elapsedMs=" << result.elapsedMilliseconds << '\n';
    return 0;
}
