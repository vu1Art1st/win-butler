#include "winbutler/shell/menu_preview.h"

#include <Windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <UIAutomationClient.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace winbutler::shell {

namespace {

using Microsoft::WRL::ComPtr;

struct MenuProbeTarget {
    std::wstring path;
    bool folderBackground = false;
    bool desktopBackground = false;
};

std::wstring TemporaryFilePath() {
    wchar_t tempDirectory[MAX_PATH]{};
    if (GetTempPathW(static_cast<DWORD>(std::size(tempDirectory)), tempDirectory) == 0) {
        return {};
    }
    wchar_t tempFile[MAX_PATH]{};
    if (GetTempFileNameW(tempDirectory, L"wbk", 0, tempFile) == 0) {
        return {};
    }
    DeleteFileW(tempFile);
    const std::wstring textFile = std::wstring(tempFile) + L".txt";
    HANDLE handle = CreateFileW(
        textFile.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_TEMPORARY,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return {};
    }
    CloseHandle(handle);
    return textFile;
}

std::wstring CurrentExecutablePath() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    return length == 0 ? std::wstring{} : std::wstring(buffer.data(), length);
}

std::wstring TempDirectoryPath() {
    wchar_t tempDirectory[MAX_PATH]{};
    const DWORD length = GetTempPathW(static_cast<DWORD>(std::size(tempDirectory)), tempDirectory);
    return length == 0 ? std::wstring{} : std::wstring(tempDirectory, length);
}

void SafeGetCommandString(
    IContextMenu* context,
    UINT commandId,
    UINT flags,
    wchar_t* text,
    UINT capacity) {
    if (text == nullptr || capacity == 0) {
        return;
    }
    text[0] = L'\0';
    if (context == nullptr || commandId == 0) {
        return;
    }
    UINT reserved = 0;
    HRESULT status = E_FAIL;
    __try {
        status = context->GetCommandString(
            commandId,
            flags,
            &reserved,
            reinterpret_cast<LPSTR>(text),
            capacity);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        status = E_FAIL;
    }
    if (FAILED(status)) {
        text[0] = L'\0';
    }
}

bool HasExpandCollapsePattern(IUIAutomationElement* element) {
    if (element == nullptr) {
        return false;
    }
    IUnknown* pattern = nullptr;
    const HRESULT status = element->GetCurrentPattern(UIA_ExpandCollapsePatternId, &pattern);
    const bool available = SUCCEEDED(status) && pattern != nullptr;
    if (pattern != nullptr) {
        pattern->Release();
    }
    return available;
}

bool HasMenuAncestor(
    IUIAutomationTreeWalker* walker, IUIAutomationElement* element, bool* menuBar) {
    if (menuBar != nullptr) {
        *menuBar = false;
    }
    ComPtr<IUIAutomationElement> current;
    if (walker == nullptr || FAILED(walker->GetParentElement(element, &current)) || !current) {
        return false;
    }
    for (int depth = 0; depth < 10 && current; ++depth) {
        CONTROLTYPEID controlType = 0;
        current->get_CurrentControlType(&controlType);
        if (controlType == UIA_MenuBarControlTypeId) {
            if (menuBar != nullptr) {
                *menuBar = true;
            }
            return false;
        }
        if (controlType == UIA_MenuControlTypeId) {
            return true;
        }
        ComPtr<IUIAutomationElement> parent;
        if (FAILED(walker->GetParentElement(current.Get(), &parent)) || !parent) {
            break;
        }
        current = std::move(parent);
    }
    return false;
}

bool CaptureModernMenuItems(
    IUIAutomation* automation, std::vector<ShellMenuPreviewNode>* items, std::string* error) {
    if (automation == nullptr || items == nullptr) {
        return false;
    }
    ComPtr<IUIAutomationElement> root;
    if (FAILED(automation->GetRootElement(&root)) || !root) {
        if (error != nullptr) {
            *error = "无法读取桌面 UI Automation 根节点。";
        }
        return false;
    }
    VARIANT controlType{};
    VariantInit(&controlType);
    controlType.vt = VT_I4;
    controlType.lVal = UIA_MenuItemControlTypeId;
    ComPtr<IUIAutomationCondition> condition;
    if (FAILED(automation->CreatePropertyCondition(
            UIA_ControlTypePropertyId, controlType, &condition)) ||
        !condition) {
        if (error != nullptr) {
            *error = "无法创建现代菜单 UI Automation 条件。";
        }
        return false;
    }
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_ControlViewWalker(&walker)) || !walker) {
        if (error != nullptr) {
            *error = "无法读取 UI Automation 控件树。";
        }
        return false;
    }

    ComPtr<IUIAutomationElementArray> elements;
    if (FAILED(root->FindAll(TreeScope_Subtree, condition.Get(), &elements)) || !elements) {
        if (error != nullptr) {
            *error = "当前桌面没有可读取的 UI Automation 菜单项。";
        }
        return false;
    }

    int length = 0;
    elements->get_Length(&length);
    struct PositionedNode {
        RECT rect{};
        ShellMenuPreviewNode node;
    };
    std::vector<PositionedNode> positioned;
    std::vector<PositionedNode> anchorFallback;
    std::set<std::string> seenItems;
    POINT anchor{};
    GetCursorPos(&anchor);
    int sequence = 0;
    for (int index = 0; index < length; ++index) {
        ComPtr<IUIAutomationElement> element;
        if (FAILED(elements->GetElement(index, &element)) || !element) {
            continue;
        }
        BOOL offscreen = TRUE;
        if (FAILED(element->get_CurrentIsOffscreen(&offscreen)) || offscreen) {
            continue;
        }
        BSTR name = nullptr;
        if (FAILED(element->get_CurrentName(&name)) || name == nullptr) {
            if (name != nullptr) {
                SysFreeString(name);
            }
            continue;
        }
        const std::wstring wideName(name);
        SysFreeString(name);
        if (wideName.empty()) {
            continue;
        }
        RECT rect{};
        if (FAILED(element->get_CurrentBoundingRectangle(&rect)) ||
            rect.right <= rect.left || rect.bottom <= rect.top) {
            continue;
        }
        const std::string dedupeKey =
            ToUtf8(wideName) + "|" + std::to_string(rect.left) + "|" + std::to_string(rect.top) +
            "|" + std::to_string(rect.right) + "|" + std::to_string(rect.bottom);
        if (!seenItems.insert(dedupeKey).second) {
            continue;
        }
        bool menuBar = false;
        const bool contextMenuAncestor = HasMenuAncestor(walker.Get(), element.Get(), &menuBar);
        if (menuBar) {
            continue;
        }
        BOOL enabled = TRUE;
        element->get_CurrentIsEnabled(&enabled);
        ShellMenuPreviewNode node;
        node.stableId = "modern-menu|" + std::to_string(sequence++) + "|" + ToUtf8(wideName);
        node.displayName = ToUtf8(wideName);
        node.enabled = enabled != FALSE;
        node.submenu = HasExpandCollapsePattern(element.Get());
        PositionedNode positionedNode{rect, std::move(node)};
        if (contextMenuAncestor) {
            positioned.push_back(std::move(positionedNode));
        } else {
            const long centerX = rect.left + (rect.right - rect.left) / 2;
            const long centerY = rect.top + (rect.bottom - rect.top) / 2;
            if (std::abs(centerX - anchor.x) <= 800 && std::abs(centerY - anchor.y) <= 800) {
                anchorFallback.push_back(std::move(positionedNode));
            }
        }
    }
    if (positioned.empty()) {
        positioned = std::move(anchorFallback);
    }
    std::sort(positioned.begin(), positioned.end(), [](const PositionedNode& left, const PositionedNode& right) {
        if (left.rect.top != right.rect.top) {
            return left.rect.top < right.rect.top;
        }
        if (left.rect.left != right.rect.left) {
            return left.rect.left < right.rect.left;
        }
        return left.node.displayName < right.node.displayName;
    });
    items->clear();
    for (PositionedNode& positionedNode : positioned) {
        items->push_back(std::move(positionedNode.node));
    }
    return !items->empty();
}

void EnumerateMenu(
    HMENU menu,
    IContextMenu* context,
    MenuScene scene,
    int depth,
    int& sequence,
    std::vector<ShellMenuPreviewNode>* output) {
    if (menu == nullptr || output == nullptr || depth > 8) {
        return;
    }
    const int count = GetMenuItemCount(menu);
    for (int index = 0; index < count && sequence < 500; ++index) {
        MENUITEMINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING;
        wchar_t label[1024]{};
        info.dwTypeData = label;
        info.cch = static_cast<UINT>(std::size(label));
        if (!GetMenuItemInfoW(menu, static_cast<UINT>(index), TRUE, &info)) {
            continue;
        }

        ShellMenuPreviewNode node;
        node.depth = depth;
        node.separator = (info.fType & MFT_SEPARATOR) != 0;
        node.enabled = (info.fState & MFS_DISABLED) == 0;
        node.submenu = info.hSubMenu != nullptr;
        node.verb.clear();
        node.helpText.clear();
        if (!node.separator && node.displayName.empty()) {
            wchar_t verb[512]{};
            SafeGetCommandString(context, info.wID, GCS_VERBW, verb, static_cast<UINT>(std::size(verb)));
            node.displayName = ToUtf8(verb);
        }
        node.displayName = node.separator ? std::string{} : ToUtf8(label);
        if (!node.separator && node.displayName.empty()) {
            node.displayName = node.verb.empty() ? "菜单命令" : node.verb;
        }
        node.stableId =
            "shell-menu|" + SceneName(scene) + "|" + std::to_string(depth) + "|" +
            std::to_string(sequence) + "|" + node.verb;
        ++sequence;
        if (node.submenu) {
            EnumerateMenu(info.hSubMenu, context, scene, depth + 1, sequence, &node.children);
        }
        output->push_back(std::move(node));
    }
}

HRESULT CreateContextMenuForTargetRaw(
    const MenuProbeTarget& target,
    IContextMenu** context) {
    if (context == nullptr) {
        return E_POINTER;
    }
    *context = nullptr;
    if (target.desktopBackground) {
        IShellFolder* desktop = nullptr;
        HRESULT status = SHGetDesktopFolder(&desktop);
        if (FAILED(status)) {
            return status;
        }
        status = desktop->CreateViewObject(nullptr, IID_IContextMenu, reinterpret_cast<void**>(context));
        desktop->Release();
        return status;
    }

    PIDLIST_ABSOLUTE pidl = nullptr;
    HRESULT status = SHParseDisplayName(target.path.c_str(), nullptr, &pidl, 0, nullptr);
    if (FAILED(status) || pidl == nullptr) {
        return FAILED(status) ? status : E_FAIL;
    }

    if (target.folderBackground) {
        IShellFolder* folder = nullptr;
        status = SHBindToObject(
            nullptr,
            pidl,
            nullptr,
            IID_IShellFolder,
            reinterpret_cast<void**>(&folder));
        if (SUCCEEDED(status) && folder) {
            status = folder->CreateViewObject(
                nullptr,
                IID_IContextMenu,
                reinterpret_cast<void**>(context));
            folder->Release();
        }
    } else {
        IShellFolder* parent = nullptr;
        PCUITEMID_CHILD child = nullptr;
        status = SHBindToParent(
            pidl,
            IID_IShellFolder,
            reinterpret_cast<void**>(&parent),
            &child);
        if (SUCCEEDED(status) && parent && child != nullptr) {
            status = parent->GetUIObjectOf(
                nullptr,
                1,
                &child,
                IID_IContextMenu,
                nullptr,
                reinterpret_cast<void**>(context));
        }
        if (parent != nullptr) {
            parent->Release();
        }
    }
    CoTaskMemFree(pidl);
    return status;
}

bool ProbeMenuNoThrow(
    const MenuProbeTarget* target,
    MenuScene scene,
    std::vector<ShellMenuPreviewNode>* items,
    std::string* error) {
    IContextMenu* context = nullptr;
    HMENU menu = nullptr;
    bool ok = false;
    __try {
        const HRESULT contextStatus = CreateContextMenuForTargetRaw(*target, &context);
        if (FAILED(contextStatus) || context == nullptr) {
            if (error != nullptr) {
                *error = "无法取得 Shell 上下文菜单接口。";
            }
        } else {
            menu = CreatePopupMenu();
            if (menu == nullptr) {
                if (error != nullptr) {
                    *error = "无法创建菜单枚举句柄。";
                }
            } else {
                const HRESULT queryStatus = context->QueryContextMenu(
                    menu,
                    0,
                    1,
                    0x7fff,
                    CMF_NORMAL | CMF_EXTENDEDVERBS);
                if (FAILED(queryStatus)) {
                    if (error != nullptr) {
                        *error = "Shell 菜单查询失败。";
                    }
                } else {
                    int sequence = 0;
                    EnumerateMenu(menu, context, scene, 0, sequence, items);
                    ok = true;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (error != nullptr) {
            *error = "Shell 扩展在菜单枚举期间触发异常；已中止预览。";
        }
        ok = false;
    }
    if (menu != nullptr) {
        DestroyMenu(menu);
    }
    if (context != nullptr) {
        context->Release();
    }
    return ok;
}

}  // namespace

ShellMenuPreview ProbeShellMenu(MenuScene scene) {
    const auto start = std::chrono::steady_clock::now();
    ShellMenuPreview result;
    result.scene = scene;

    MenuProbeTarget target;
    std::wstring temporaryFile;
    switch (scene) {
        case MenuScene::File:
            target.path = CurrentExecutablePath();
            if (target.path.empty()) {
                temporaryFile = TemporaryFilePath();
                target.path = temporaryFile;
            }
            break;
        case MenuScene::Directory:
            target.path = TempDirectoryPath();
            break;
        case MenuScene::DirectoryBackground:
            target.path = TempDirectoryPath();
            target.folderBackground = true;
            break;
        case MenuScene::Drive:
            target.path = L"C:\\";
            break;
        case MenuScene::DesktopBackground:
            target.desktopBackground = true;
            break;
        default:
            result.error = "该场景没有可用的 Shell 上下文菜单预览目标。";
            return result;
    }
    if (target.path.empty() && !target.desktopBackground) {
        result.error = "无法创建或定位 Shell 菜单预览目标。";
        return result;
    }

    const HRESULT oleStatus = OleInitialize(nullptr);
    const bool oleInitialized = SUCCEEDED(oleStatus);
    result.ok = ProbeMenuNoThrow(&target, scene, &result.items, &result.error);
    if (!result.ok) {
        result.items.clear();
    }
    if (oleInitialized) {
        OleUninitialize();
    }
    if (!temporaryFile.empty()) {
        DeleteFileW(temporaryFile.c_str());
    }
    const auto end = std::chrono::steady_clock::now();
    result.elapsedMilliseconds =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count());
    return result;
}

ShellMenuPreview ProbeModernMenu(MenuScene scene, std::uint32_t waitMilliseconds) {
    const auto start = std::chrono::steady_clock::now();
    ShellMenuPreview result;
    result.scene = scene;
    result.modern = true;

    const HRESULT comStatus = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool comInitialized = SUCCEEDED(comStatus);
    ComPtr<IUIAutomation> automation;
    const HRESULT automationStatus = CoCreateInstance(
        CLSID_CUIAutomation,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&automation));
    if (FAILED(automationStatus) || !automation) {
        result.error = "无法初始化 Windows UI Automation。";
    } else {
        const auto deadline =
            start + std::chrono::milliseconds(std::max<std::uint32_t>(waitMilliseconds, 1000));
        while (std::chrono::steady_clock::now() < deadline) {
            std::string captureError;
            if (CaptureModernMenuItems(automation.Get(), &result.items, &captureError)) {
                result.ok = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(180));
        }
    }
    if (!result.ok && result.error.empty()) {
        result.error =
            "等待超时，未在当前桌面发现可见的 Windows 11 现代右键菜单。请保持 Explorer 菜单打开后重试。";
    }
    if (comInitialized) {
        CoUninitialize();
    }
    const auto end = std::chrono::steady_clock::now();
    result.elapsedMilliseconds =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count());
    return result;
}

}  // namespace winbutler::shell
