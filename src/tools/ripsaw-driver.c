/* ripsaw-driver (Windows): gives the Ripsaw the WinUSB driver that is part of Windows (decision 025).
 *
 * The card has no driver of its own on Windows, and Windows doesn't choose WinUSB by itself. This does what
 * Device Manager does under "Let me pick from a list": it selects Microsoft's "WinUsb Device" entry from
 * %windir%\INF\winusb.inf for this one device and installs it with DiInstallDevice. No driver file and no
 * certificate is added. The choice belongs to the USB port, so another port needs it again.
 * Nothing is sent to the card.
 *
 *   ripsaw-driver               checks, explains and offers to set it up (Start menu)
 *   ripsaw-driver --installer   the same, but says nothing when all is well
 *   ripsaw-driver --check       prints the state, changes nothing; exit code = state
 *   ripsaw-driver --install     does it, no questions; needs administrator rights; exit code = state afterwards
 *
 * It refuses to replace another driver (Razer's): the user has to remove that first. */
#include <windows.h>
#include <setupapi.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum { ST_READY = 0, ST_NOT_CONNECTED = 1, ST_NO_DRIVER = 2, ST_OTHER_DRIVER = 3, ST_ERROR = 4 };

#define CARD_ID L"USB\\VID_1532&PID_0D00"
#define WINUSB_ID L"USB\\MS_COMP_WINUSB" /* the generic entry in winusb.inf, the same in every language */
static const wchar_t TITLE[] = L"Ripsaw USB driver";

/* Is `want` one of the strings in this double-NUL-terminated list? */
static int in_list(const wchar_t *list, const wchar_t *want)
{
    for (; *list; list += wcslen(list) + 1)
        if (_wcsicmp(list, want) == 0) return 1;
    return 0;
}

/* Finds the connected card. Returns the device set (INVALID_HANDLE_VALUE: error); *found says if it is there. */
static HDEVINFO find_card(SP_DEVINFO_DATA *dev, int *found, wchar_t *service, size_t service_cap)
{
    *found = 0;
    service[0] = 0;
    HDEVINFO set = SetupDiGetClassDevsW(NULL, L"USB", NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return set;
    for (DWORD i = 0;; i++) {
        memset(dev, 0, sizeof *dev);
        dev->cbSize = sizeof *dev;
        if (!SetupDiEnumDeviceInfo(set, i, dev)) return set;
        wchar_t ids[1024] = L""; /* zero-filled and read short: always ends in two NULs */
        if (!SetupDiGetDeviceRegistryPropertyW(set, dev, SPDRP_HARDWAREID, NULL, (BYTE *)ids, sizeof ids - 2 * sizeof ids[0], NULL))
            continue;
        if (!in_list(ids, CARD_ID)) continue;
        *found = 1;
        if (!SetupDiGetDeviceRegistryPropertyW(set, dev, SPDRP_SERVICE, NULL, (BYTE *)service,
                                               (DWORD)((service_cap - 1) * sizeof *service), NULL))
            service[0] = 0; /* no driver */
        return set;
    }
}

static int state_of(int found, const wchar_t *service)
{
    if (!found) return ST_NOT_CONNECTED;
    if (!service[0]) return ST_NO_DRIVER;
    return _wcsicmp(service, L"WINUSB") == 0 ? ST_READY : ST_OTHER_DRIVER;
}

/* Finds Microsoft's generic WinUSB entry for this device. 0 = found, else a Windows error code. */
static DWORD find_winusb(HDEVINFO set, SP_DEVINFO_DATA *dev, SP_DRVINFO_DATA_W *drv)
{
    SP_DEVINSTALL_PARAMS_W p;
    memset(&p, 0, sizeof p);
    p.cbSize = sizeof p;
    if (!SetupDiGetDeviceInstallParamsW(set, dev, &p)) return GetLastError();
    wchar_t win[MAX_PATH];
    UINT n = GetSystemWindowsDirectoryW(win, MAX_PATH);
    if (n == 0 || n > MAX_PATH - 20) return ERROR_PATH_NOT_FOUND;
    wcscpy(p.DriverPath, win);
    wcscat(p.DriverPath, L"\\INF\\winusb.inf");
    p.Flags |= DI_ENUMSINGLEINF;                /* only this file */
    p.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;  /* USB drivers are normally hidden from manual choice */
    if (!SetupDiSetDeviceInstallParamsW(set, dev, &p)) return GetLastError();
    if (!SetupDiBuildDriverInfoList(set, dev, SPDIT_CLASSDRIVER)) return GetLastError();
    for (DWORD i = 0;; i++) {
        memset(drv, 0, sizeof *drv);
        drv->cbSize = sizeof *drv;
        if (!SetupDiEnumDriverInfoW(set, dev, SPDIT_CLASSDRIVER, i, drv)) return GetLastError(); /* ERROR_NO_MORE_ITEMS */
        union { SP_DRVINFO_DETAIL_DATA_W d; BYTE raw[8192]; } u;
        memset(&u, 0, sizeof u);
        u.d.cbSize = sizeof u.d;
        /* leave two characters unused at the end, so the ID list always ends in two NULs */
        if (!SetupDiGetDriverInfoDetailW(set, dev, drv, &u.d, sizeof u - 2 * sizeof(wchar_t), NULL)) continue;
        /* HardwareID holds the hardware ID and, from CompatIDsOffset on, the compatible IDs */
        if (_wcsicmp(u.d.HardwareID, WINUSB_ID) == 0) return 0;
        if (u.d.CompatIDsLength && in_list(u.d.HardwareID + u.d.CompatIDsOffset, WINUSB_ID)) return 0;
    }
}

/* DiInstallDevice from Windows' newdev.dll, looked up at run time: MinGW's import library doesn't have it. */
static DWORD install_driver(HDEVINFO set, SP_DEVINFO_DATA *dev, SP_DRVINFO_DATA_W *drv, BOOL *reboot)
{
    typedef BOOL(WINAPI * install_fn)(HWND, HDEVINFO, SP_DEVINFO_DATA *, SP_DRVINFO_DATA_W *, DWORD, BOOL *);
    install_fn fn = NULL;
    HMODULE lib = LoadLibraryExW(L"newdev.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return GetLastError();
    FARPROC p = GetProcAddress(lib, "DiInstallDevice");
    DWORD err = p ? 0 : GetLastError();
    memcpy(&fn, &p, sizeof fn);
    if (p && !fn(NULL, set, dev, drv, 0, reboot)) err = GetLastError();
    FreeLibrary(lib);
    return err;
}

/* Current state; with `install`, sets the driver first when none is there. *err: Windows error code or 0. */
static int run(int install, DWORD *err, int *reboot, wchar_t *service, size_t service_cap)
{
    SP_DEVINFO_DATA dev;
    int found;
    *err = 0;
    *reboot = 0;
    HDEVINFO set = find_card(&dev, &found, service, service_cap);
    if (set == INVALID_HANDLE_VALUE) { *err = GetLastError(); return ST_ERROR; }
    int st = state_of(found, service);
    if (install && st == ST_NO_DRIVER) {
        SP_DRVINFO_DATA_W drv;
        BOOL rb = FALSE;
        *err = find_winusb(set, &dev, &drv);
        if (*err == 0 && !SetupDiSetSelectedDriverW(set, &dev, &drv)) *err = GetLastError();
        if (*err == 0) *err = install_driver(set, &dev, &drv, &rb);
        *reboot = rb != 0;
        SetupDiDestroyDeviceInfoList(set);
        if (*err) return ST_ERROR;
        set = find_card(&dev, &found, service, service_cap); /* look again: is it really there? */
        if (set == INVALID_HANDLE_VALUE) { *err = GetLastError(); return ST_ERROR; }
        st = state_of(found, service);
    }
    SetupDiDestroyDeviceInfoList(set);
    return st;
}

static int say(UINT type, const wchar_t *text) { return MessageBoxW(NULL, text, TITLE, type | MB_SETFOREGROUND); }

/* Starts this program again as administrator (Windows asks the user). Returns the exit code, or -1 if refused. */
static int elevated_install(void)
{
    wchar_t self[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, self, MAX_PATH), code = ST_ERROR;
    if (n == 0 || n >= MAX_PATH) return ST_ERROR;
    SHELLEXECUTEINFOW x;
    memset(&x, 0, sizeof x);
    x.cbSize = sizeof x;
    x.fMask = SEE_MASK_NOCLOSEPROCESS;
    x.lpVerb = L"runas";
    x.lpFile = self;
    x.lpParameters = L"--install";
    x.nShow = SW_HIDE;
    if (!ShellExecuteExW(&x) || !x.hProcess) return GetLastError() == ERROR_CANCELLED ? -1 : ST_ERROR;
    WaitForSingleObject(x.hProcess, INFINITE);
    if (!GetExitCodeProcess(x.hProcess, &code)) code = ST_ERROR;
    CloseHandle(x.hProcess);
    return (int)code;
}

static int interactive(int quiet_when_ready)
{
    wchar_t service[128];
    DWORD err;
    int reboot;
    for (;;) {
        int st = run(0, &err, &reboot, service, 128);
        if (st == ST_READY) {
            if (!quiet_when_ready) say(MB_OK | MB_ICONINFORMATION, L"The Ripsaw is connected and its driver is set up. There is nothing to do.");
            return st;
        }
        if (st == ST_NOT_CONNECTED) {
            if (say(MB_RETRYCANCEL | MB_ICONINFORMATION,
                    L"The Ripsaw isn't connected.\n\nPlug it into a USB 3 port, wait a few seconds and choose Retry.\n\n"
                    L"You can also do this later: open \"Ripsaw USB driver\" in the Start menu.") == IDRETRY)
                continue;
            return st;
        }
        if (st == ST_OTHER_DRIVER) {
            wchar_t t[600];
            swprintf(t, 600, L"The Ripsaw already uses another driver (\"%ls\"), probably Razer's. OBS can't use the card "
                             L"through this plugin with that driver.\n\nTo change it, open Device Manager, right-click the "
                             L"Ripsaw, choose \"Uninstall device\" and tick the box that removes the driver. Then replug the "
                             L"card and open \"Ripsaw USB driver\" in the Start menu.", service);
            say(MB_OK | MB_ICONWARNING, t);
            return st;
        }
        if (st == ST_NO_DRIVER) {
            if (say(MB_OKCANCEL | MB_ICONINFORMATION,
                    L"The Ripsaw needs a USB driver. The right one, WinUSB from Microsoft, is already part of Windows and "
                    L"only has to be chosen for this card.\n\nWindows will ask for your permission.") != IDOK)
                return st;
            st = elevated_install();
            if (st == ST_READY) {
                say(MB_OK | MB_ICONINFORMATION, L"Done. The Ripsaw is ready.\n\nIf you move it to another USB port later, open "
                                                L"\"Ripsaw USB driver\" in the Start menu again.");
                return st;
            }
            if (st < 0) return ST_NO_DRIVER; /* the user said no to Windows' question */
        }
        say(MB_OK | MB_ICONERROR, L"The driver could not be set up.\n\nYou can do it by hand in Device Manager. The steps are in "
                                  L"\"Read me.txt\" in the Ripsaw for OBS folder.");
        return ST_ERROR;
    }
}

int main(int argc, char **argv)
{
    static const char *const names[] = {"ready (WinUSB)", "card not connected", "no driver", "another driver", "error"};
    const char *mode = argc > 1 ? argv[1] : "";
    wchar_t service[128];
    DWORD err;
    int reboot;
    if (argc == 1 || strcmp(mode, "--installer") == 0) return interactive(argc > 1);
    if (strcmp(mode, "--install") == 0) return run(1, &err, &reboot, service, 128);
    if (strcmp(mode, "--check") != 0) { fprintf(stderr, "usage: ripsaw-driver [--installer | --check | --install]\n"); return ST_ERROR; }
    int st = run(0, &err, &reboot, service, 128);
    printf("state: %s%s%ls (error %lu)\n", names[st], service[0] ? ", service " : "", service, err);
    if (st != ST_NOT_CONNECTED && st != ST_ERROR) { /* would the right entry be found? changes nothing */
        SP_DEVINFO_DATA dev;
        SP_DRVINFO_DATA_W drv;
        int found;
        HDEVINFO set = find_card(&dev, &found, service, 128);
        if (set != INVALID_HANDLE_VALUE && found) {
            err = find_winusb(set, &dev, &drv);
            if (err) printf("WinUSB entry: not found (error %lu)\n", err);
            else printf("WinUSB entry: \"%ls\" from %ls\n", drv.Description, drv.ProviderName);
        }
        if (set != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(set);
    }
    return st;
}
