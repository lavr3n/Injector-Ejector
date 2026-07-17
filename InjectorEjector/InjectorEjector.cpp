#include <windows.h>
#include <tlhelp32.h>
#include <commctrl.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <algorithm>
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#pragma comment(lib, "comctl32.lib")
#define IDC_PROC_COMBO  101
#define IDC_DLL_LIST    102
#define IDC_BTN_INJECT  104
#define IDC_BTN_UNLOAD  105
#define IDC_BTN_GITHUB  106
#define IDT_REFRESH_TIMER 1001
HWND hComboProc, hListDll, hBtnInject, hBtnUnload, hBtnGithub, hStaticTarget, hStaticDlls;
HIMAGELIST hImageList;
HFONT hLinkFont = nullptr, hLinkFontUnderline = nullptr;
bool bMouseOverLink = false;
struct ProcessData {
    DWORD pid;
    std::wstring name;
    std::wstring fullPath;
};
std::vector<ProcessData> currentProcesses;
std::vector<std::wstring> currentDlls;
DWORD selectedPid = 0;
std::wstring lastErrorStatus = L"";
typedef NTSTATUS(NTAPI* pfnNtCreateThreadEx)(PHANDLE, ACCESS_MASK, PVOID, HANDLE, PVOID, PVOID, ULONG, ULONG_PTR, SIZE_T, SIZE_T, PVOID);
typedef NTSTATUS(NTAPI* pfnRtlCreateUserThread)(HANDLE, PVOID, BOOLEAN, ULONG, PULONG, PULONG, PVOID, PVOID, PHANDLE, PVOID);
LRESULT CALLBACK ComboInternalSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (uMsg == WM_MOUSEWHEEL) {
        if (!((BOOL)SendMessage(hWnd, CB_GETDROPPEDSTATE, 0, 0))) return 0;
    }
    return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}
LRESULT CALLBACK GithubLinkProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    switch (uMsg) {
    case WM_SETCURSOR:
        SetCursor(LoadCursor(nullptr, IDC_HAND));
        return TRUE;
    case WM_MOUSEMOVE: {
        if (!bMouseOverLink) {
            bMouseOverLink = true;
            SendMessage(hWnd, WM_SETFONT, (WPARAM)hLinkFontUnderline, TRUE);
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hWnd, 0 };
            TrackMouseEvent(&tme);
        }
        break;
    }
    case WM_MOUSELEAVE:
        bMouseOverLink = false;
        SendMessage(hWnd, WM_SETFONT, (WPARAM)hLinkFont, TRUE);
        break;
    }
    return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}
void EnableAllPossiblePrivileges() {
    HANDLE hToken;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) return;
    const wchar_t* privileges[] = { SE_DEBUG_NAME, SE_TAKE_OWNERSHIP_NAME, SE_SECURITY_NAME, SE_INC_BASE_PRIORITY_NAME, SE_ASSIGNPRIMARYTOKEN_NAME, SE_LOAD_DRIVER_NAME, SE_SYSTEM_ENVIRONMENT_NAME, SE_TCB_NAME };
    for (const auto& priv : privileges) {
        LUID luid;
        if (LookupPrivilegeValue(nullptr, priv, &luid)) {
            TOKEN_PRIVILEGES tkp;
            tkp.PrivilegeCount = 1;
            tkp.Privileges[0].Luid = luid;
            tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            AdjustTokenPrivileges(hToken, FALSE, &tkp, sizeof(tkp), nullptr, nullptr);
        }
    }
    CloseHandle(hToken);
}
std::wstring GetProcessFullPath(DWORD pid) {
    std::wstring path = L"";
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (hProc) {
        wchar_t buffer[MAX_PATH];
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(hProc, 0, buffer, &size)) path = buffer;
        CloseHandle(hProc);
    }
    return path;
}
int GetProcessIconIndex(const std::wstring& fullPath) {
    SHFILEINFOW sfi = { 0 };
    DWORD_PTR hr = 0;
    if (!fullPath.empty()) hr = SHGetFileInfoW(fullPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON);
    if (!hr || !sfi.hIcon) hr = SHGetFileInfoW(L".exe", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES);
    if (hr && sfi.hIcon) {
        int idx = ImageList_AddIcon(hImageList, sfi.hIcon);
        DestroyIcon(sfi.hIcon);
        return idx;
    }
    return 0;
}
void RefreshProcessesRealTime() {
    if ((BOOL)SendMessage(hComboProc, CB_GETDROPPEDSTATE, 0, 0)) return;
    std::vector<ProcessData> newProcesses;
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32 pe32;
    pe32.dwSize = sizeof(PROCESSENTRY32);
    if (Process32First(hSnapshot, &pe32)) {
        do {
            newProcesses.push_back({ pe32.th32ProcessID, pe32.szExeFile, L"" });
        } while (Process32Next(hSnapshot, &pe32));
    }
    CloseHandle(hSnapshot);
    std::sort(newProcesses.begin(), newProcesses.end(), [](const ProcessData& a, const ProcessData& b) {
        if (a.name != b.name) return a.name < b.name;
        return a.pid < b.pid;
        });
    bool hasChanged = false;
    if (newProcesses.size() != currentProcesses.size()) hasChanged = true;
    else {
        for (size_t i = 0; i < newProcesses.size(); i++) {
            if (newProcesses[i].pid != currentProcesses[i].pid || newProcesses[i].name != currentProcesses[i].name) {
                hasChanged = true;
                break;
            }
        }
    }
    if (hasChanged) {
        SendMessage(hComboProc, CB_RESETCONTENT, 0, 0);
        currentProcesses.clear();
        int targetSelectionIdx = -1;
        for (size_t i = 0; i < newProcesses.size(); i++) {
            newProcesses[i].fullPath = GetProcessFullPath(newProcesses[i].pid);
            std::wstring displayStr = newProcesses[i].name + L" (PID: " + std::to_wstring(newProcesses[i].pid) + L")";
            int iconIdx = GetProcessIconIndex(newProcesses[i].fullPath);
            COMBOBOXEXITEMW cbei = { 0 };
            cbei.mask = CBEIF_TEXT | CBEIF_IMAGE | CBEIF_SELECTEDIMAGE;
            cbei.iItem = (INT_PTR)i;
            cbei.pszText = const_cast<LPWSTR>(displayStr.c_str());
            cbei.iImage = iconIdx;
            cbei.iSelectedImage = iconIdx;
            SendMessage(hComboProc, CBEM_INSERTITEMW, 0, (LPARAM)&cbei);
            currentProcesses.push_back(newProcesses[i]);
            if (newProcesses[i].pid == selectedPid) targetSelectionIdx = (int)i;
        }
        if (targetSelectionIdx != -1) SendMessage(hComboProc, CB_SETCURSEL, targetSelectionIdx, 0);
        else selectedPid = 0;
    }
}
void RefreshDllsRealTime(DWORD pid) {
    std::vector<std::wstring> newDlls;
    if (pid == 0) {
        SendMessage(hListDll, LB_RESETCONTENT, 0, 0);
        currentDlls.clear();
        return;
    }
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (hSnapshot != INVALID_HANDLE_VALUE) {
        MODULEENTRY32 me32;
        me32.dwSize = sizeof(MODULEENTRY32);
        if (Module32First(hSnapshot, &me32)) {
            do {
                newDlls.push_back(me32.szModule);
            } while (Module32Next(hSnapshot, &me32));
        }
        CloseHandle(hSnapshot);
    }
    else {
        newDlls.push_back(L"Error: " + std::to_wstring(GetLastError()));
    }
    if (!lastErrorStatus.empty()) newDlls.insert(newDlls.begin(), lastErrorStatus);
    std::sort(newDlls.begin(), newDlls.end());
    if (newDlls != currentDlls) {
        int currentScroll = (int)SendMessage(hListDll, LB_GETTOPINDEX, 0, 0);
        int currentSel = (int)SendMessage(hListDll, LB_GETCURSEL, 0, 0);
        std::wstring savedSelText = L"";
        if (currentSel != LB_ERR && currentSel < (int)currentDlls.size()) savedSelText = currentDlls[currentSel];
        currentDlls = newDlls;
        SendMessage(hListDll, LB_RESETCONTENT, 0, 0);
        int newSelIdx = LB_ERR;
        for (size_t i = 0; i < currentDlls.size(); i++) {
            SendMessage(hListDll, LB_ADDSTRING, 0, (LPARAM)currentDlls[i].c_str());
            if (currentDlls[i] == savedSelText) newSelIdx = (int)i;
        }
        if (newSelIdx != LB_ERR) SendMessage(hListDll, LB_SETCURSEL, newSelIdx, 0);
        SendMessage(hListDll, LB_SETTOPINDEX, currentScroll, 0);
    }
}
bool InjectDLL(DWORD pid, const std::wstring& dllPath) {
    HANDLE hProc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!hProc) return false;
    BOOL isWow64 = FALSE;
    IsWow64Process(hProc, &isWow64);
    void* loc = VirtualAllocEx(hProc, nullptr, (dllPath.length() + 1) * sizeof(wchar_t), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!loc) { CloseHandle(hProc); return false; }
    WriteProcessMemory(hProc, loc, dllPath.c_str(), (dllPath.length() + 1) * sizeof(wchar_t), nullptr);
    PTHREAD_START_ROUTINE pLoadLibrary = (PTHREAD_START_ROUTINE)LoadLibraryW;
    HANDLE hThread = nullptr;
    if (isWow64 && sizeof(void*) == 8) {
        HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
        if (hNtdll) {
            pfnNtCreateThreadEx NtCreateThreadEx = (pfnNtCreateThreadEx)GetProcAddress(hNtdll, "NtCreateThreadEx");
            if (NtCreateThreadEx) NtCreateThreadEx(&hThread, THREAD_ALL_ACCESS, nullptr, hProc, pLoadLibrary, loc, 0, 0, 0, 0, nullptr);
        }
    }
    if (!hThread) hThread = CreateRemoteThread(hProc, nullptr, 0, pLoadLibrary, loc, 0, nullptr);
    if (!hThread) {
        VirtualFreeEx(hProc, loc, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return false;
    }
    WaitForSingleObject(hThread, INFINITE);
    VirtualFreeEx(hProc, loc, 0, MEM_RELEASE);
    CloseHandle(hThread);
    CloseHandle(hProc);
    return true;
}
bool UnloadDLL(DWORD pid, const std::wstring& dllName) {
    lastErrorStatus = L"";
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (hSnapshot == INVALID_HANDLE_VALUE) {
        lastErrorStatus = L"Error: " + std::to_wstring(GetLastError());
        return false;
    }
    MODULEENTRY32 me32;
    me32.dwSize = sizeof(MODULEENTRY32);
    HMODULE hModuleToUnload = nullptr;
    if (Module32First(hSnapshot, &me32)) {
        do {
            if (dllName == me32.szModule) { hModuleToUnload = me32.hModule; break; }
        } while (Module32Next(hSnapshot, &me32));
    }
    CloseHandle(hSnapshot);
    if (!hModuleToUnload) {
        lastErrorStatus = L"Error: 126";
        return false;
    }
    HANDLE hProc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!hProc) {
        lastErrorStatus = L"Error: " + std::to_wstring(GetLastError());
        return false;
    }
    BOOL isWow64 = FALSE;
    IsWow64Process(hProc, &isWow64);
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    pfnNtCreateThreadEx NtCreateThreadEx = nullptr;
    pfnRtlCreateUserThread RtlCreateUserThread = nullptr;
    if (hNtdll) {
        NtCreateThreadEx = (pfnNtCreateThreadEx)GetProcAddress(hNtdll, "NtCreateThreadEx");
        RtlCreateUserThread = (pfnRtlCreateUserThread)GetProcAddress(hNtdll, "RtlCreateUserThread");
    }
    PTHREAD_START_ROUTINE pFreeLibrary = (PTHREAD_START_ROUTINE)FreeLibrary;
    bool success = false;
    for (int i = 0; i < 15; i++) {
        HANDLE hThread = nullptr;
        if (isWow64 && sizeof(void*) == 8 && NtCreateThreadEx) NtCreateThreadEx(&hThread, THREAD_ALL_ACCESS, nullptr, hProc, pFreeLibrary, hModuleToUnload, 0, 0, 0, 0, nullptr);
        if (!hThread && RtlCreateUserThread) RtlCreateUserThread(hProc, nullptr, FALSE, 0, nullptr, nullptr, pFreeLibrary, hModuleToUnload, &hThread, nullptr);
        if (!hThread) hThread = CreateRemoteThread(hProc, nullptr, 0, pFreeLibrary, hModuleToUnload, 0, nullptr);
        if (!hThread) {
            lastErrorStatus = L"Error: " + std::to_wstring(GetLastError());
            break;
        }
        WaitForSingleObject(hThread, INFINITE);
        CloseHandle(hThread);
        HANDLE hCheckSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        bool stillExists = false;
        if (hCheckSnap != INVALID_HANDLE_VALUE) {
            MODULEENTRY32 m32;
            m32.dwSize = sizeof(MODULEENTRY32);
            if (Module32First(hCheckSnap, &m32)) {
                do {
                    if (dllName == m32.szModule) { stillExists = true; break; }
                } while (Module32Next(hCheckSnap, &m32));
            }
            CloseHandle(hCheckSnap);
        }
        if (!stillExists) { success = true; break; }
    }
    if (!success && lastErrorStatus.empty()) lastErrorStatus = L"Error: " + std::to_wstring(GetLastError());
    CloseHandle(hProc);
    return success;
}
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        EnableAllPossiblePrivileges();
        INITCOMMONCONTROLSEX icex = { sizeof(icex), ICC_USEREX_CLASSES };
        InitCommonControlsEx(&icex);
        HFONT hFont = CreateFontW(16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        hLinkFont = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        hLinkFontUnderline = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, TRUE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        hStaticTarget = CreateWindowW(L"STATIC", L"Target Process:", WS_VISIBLE | WS_CHILD, 25, 15, 110, 20, hwnd, nullptr, nullptr, nullptr);
        hStaticDlls = CreateWindowW(L"STATIC", L"Loaded DLLs:", WS_VISIBLE | WS_CHILD, 5, 45, 180, 20, hwnd, nullptr, nullptr, nullptr);
        hImageList = ImageList_Create(16, 16, ILC_COLOR32 | ILC_MASK, 100, 100);
        hComboProc = CreateWindowW(WC_COMBOBOXEXW, L"", WS_VISIBLE | WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, 135, 10, 330, 300, hwnd, (HMENU)IDC_PROC_COMBO, nullptr, nullptr);
        SendMessage(hComboProc, CBEM_SETIMAGELIST, 0, (LPARAM)hImageList);
        HWND hInternalCombo = (HWND)SendMessage(hComboProc, CBEM_GETCOMBOCONTROL, 0, 0);
        if (hInternalCombo) SetWindowSubclass(hInternalCombo, ComboInternalSubclassProc, 0, 0);
        hListDll = CreateWindowW(L"LISTBOX", L"", WS_VISIBLE | WS_CHILD | WS_BORDER | WS_VSCROLL | LBS_NOTIFY, 5, 65, 460, 205, hwnd, (HMENU)IDC_DLL_LIST, nullptr, nullptr);
        hBtnInject = CreateWindowW(L"BUTTON", L"Inject DLL", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON, 5, 255, 220, 40, hwnd, (HMENU)IDC_BTN_INJECT, nullptr, nullptr);
        hBtnUnload = CreateWindowW(L"BUTTON", L"Eject DLL", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON, 245, 255, 220, 40, hwnd, (HMENU)IDC_BTN_UNLOAD, nullptr, nullptr);
        hBtnGithub = CreateWindowW(L"STATIC", L"Github", WS_VISIBLE | WS_CHILD | SS_NOTIFY, 5, 295, 60, 20, hwnd, (HMENU)IDC_BTN_GITHUB, nullptr, nullptr);
        SetWindowSubclass(hBtnGithub, GithubLinkProc, 0, 0);
        EnumChildWindows(hwnd, [](HWND hChild, LPARAM font) -> BOOL {
            if (hChild != hBtnGithub && hChild != hStaticTarget && hChild != hStaticDlls) SendMessage(hChild, WM_SETFONT, font, TRUE);
            return TRUE;
            }, (LPARAM)hFont);
        SendMessage(hStaticTarget, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(hStaticDlls, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessage(hBtnGithub, WM_SETFONT, (WPARAM)hLinkFont, TRUE);
        RefreshProcessesRealTime();
        SetTimer(hwnd, IDT_REFRESH_TIMER, 150, nullptr);
        break;
    }
    case WM_CTLCOLORSTATIC: {
        HDC hdcStatic = (HDC)wp;
        HWND hChild = (HWND)lp;
        SetBkMode(hdcStatic, TRANSPARENT);
        if (hChild == hBtnGithub) {
            SetTextColor(hdcStatic, RGB(0, 102, 204));
        }
        else {
            SetTextColor(hdcStatic, RGB(0, 0, 0));
        }
        return (INT_PTR)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_TIMER: {
        if (wp == IDT_REFRESH_TIMER) {
            RefreshProcessesRealTime();
            RefreshDllsRealTime(selectedPid);
        }
        break;
    }
    case WM_COMMAND: {
        int wmId = LOWORD(wp);
        int wmEvent = HIWORD(wp);
        if (wmId == IDC_PROC_COMBO && wmEvent == CBN_SELCHANGE) {
            int idx = (int)SendMessage(hComboProc, CB_GETCURSEL, 0, 0);
            if (idx != CB_ERR && idx < (int)currentProcesses.size()) {
                selectedPid = currentProcesses[idx].pid;
                lastErrorStatus = L"";
                RefreshDllsRealTime(selectedPid);
            }
        }
        else if (wmId == IDC_BTN_INJECT) {
            if (selectedPid == 0) { MessageBoxW(hwnd, L"Please select a target process first!", L"Notification", MB_OK | MB_ICONWARNING); break; }
            OPENFILENAMEW ofn;
            wchar_t szFile[260] = { 0 };
            ZeroMemory(&ofn, sizeof(ofn));
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFile = szFile;
            ofn.nMaxFile = sizeof(szFile);
            ofn.lpstrFilter = L"Dynamic Link Library (*.dll)\0*.dll\0";
            ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) {
                InjectDLL(selectedPid, szFile);
                RefreshDllsRealTime(selectedPid);
            }
        }
        else if (wmId == IDC_BTN_UNLOAD) {
            int dllIdx = (int)SendMessage(hListDll, LB_GETCURSEL, 0, 0);
            if (selectedPid == 0 || dllIdx == CB_ERR) { MessageBoxW(hwnd, L"Please select a module from the list!", L"Notification", MB_OK | MB_ICONWARNING); break; }
            wchar_t dllName[260];
            SendMessage(hListDll, LB_GETTEXT, dllIdx, (LPARAM)dllName);
            if (dllName[0] == L'E' && dllName[1] == L'r') break;
            UnloadDLL(selectedPid, dllName);
            RefreshDllsRealTime(selectedPid);
        }
        else if (wmId == IDC_BTN_GITHUB && wmEvent == STN_CLICKED) {
            ShellExecuteW(nullptr, L"open", L"https://github.com/lavr3n", nullptr, nullptr, SW_SHOWNORMAL);
        }
        break;
    }
    case WM_DESTROY: {
        HWND hInternalCombo = (HWND)SendMessage(hComboProc, CBEM_GETCOMBOCONTROL, 0, 0);
        if (hInternalCombo) RemoveWindowSubclass(hInternalCombo, ComboInternalSubclassProc, 0);
        KillTimer(hwnd, IDT_REFRESH_TIMER);
        ImageList_Destroy(hImageList);
        if (hLinkFont) DeleteObject(hLinkFont);
        if (hLinkFontUnderline) DeleteObject(hLinkFontUnderline);
        PostQuitMessage(0);
        break;
    }
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return 0;
}
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    MessageBoxW(nullptr,
        L"WARNING:\nUsing this tool on critical system processes may trigger a Blue Screen of Death (BSOD) or freeze your system. Injecting modules into protected online games can result in permanent account bans by anti-cheat systems. Use at your own risk.",
        L"Safety Warning", MB_OK | MB_ICONWARNING | MB_NOFOCUS);
    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW), CS_HREDRAW | CS_VREDRAW, WndProc, 0, 0, hInst, LoadIconW(hInst, MAKEINTRESOURCEW(1)), LoadCursor(nullptr, IDC_ARROW), (HBRUSH)(COLOR_WINDOW + 1), nullptr, L"DllManagerClass", nullptr };
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, L"DllManagerClass", L"Injector & Ejector", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT, 485, 350, nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nCmdShow);
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return (int)msg.wParam;
}