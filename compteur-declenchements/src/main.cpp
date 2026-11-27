// Compteur de déclenchements — Canon EOS (Windows)
//
// Lit le nombre de déclenchements d'un boîtier Canon EOS branché en USB,
// via le pilote Windows standard (WPD / MTP) : aucun pilote à installer,
// EOS Utility et l'import de photos continuent de fonctionner.
//
// Deux méthodes, dans l'ordre :
//   1. propriété PTP 0xD1AC (boîtiers jusqu'à DIGIC 5 : 5D Mark III, 70D...)
//   2. canal « usine » Canon 0x9052/0x9053 (DIGIC 6 et plus : 80D, 5D Mark IV...)
//
// Le programme n'envoie que des commandes de LECTURE (voir canon_protocol.h).

#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <portabledevicetypes.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

#include "canon_protocol.h"

static const wchar_t* APP_VERSION = L"1.0";

// ---------------------------------------------------------------------------
// Définitions COM de l'API Windows Portable Devices (PortableDeviceApi.h)
// ---------------------------------------------------------------------------

static const CLSID CLSID_PortableDeviceManager_ = {0x0af10cec, 0x2ecd, 0x4b92, {0x95, 0x81, 0x34, 0xf6, 0xae, 0x06, 0x37, 0xf3}};
static const IID IID_IPortableDeviceManager_ = {0xa1567595, 0x4c2f, 0x4574, {0xa6, 0xfa, 0xec, 0xef, 0x91, 0x7b, 0x9a, 0x40}};
static const CLSID CLSID_PortableDevice_ = {0x728a21c5, 0x3d9e, 0x48d7, {0x98, 0x10, 0x86, 0x48, 0x48, 0xf0, 0xf4, 0x04}};
static const IID IID_IPortableDevice_ = {0x625e2df8, 0x6392, 0x4cf0, {0x9a, 0xd1, 0x3c, 0xfa, 0x5f, 0x17, 0x77, 0x5c}};
static const CLSID CLSID_PortableDeviceValues_ = {0x0c15d503, 0xd017, 0x47ce, {0x90, 0x16, 0x7b, 0x3f, 0x97, 0x87, 0x21, 0xcc}};
static const IID IID_IPortableDeviceValues_ = {0x6848f6f2, 0x3155, 0x4f86, {0xb6, 0xf5, 0x26, 0x3e, 0xee, 0xab, 0x31, 0x43}};
static const CLSID CLSID_PortableDevicePropVariantCollection_ = {0x08a99e2f, 0x6d6d, 0x4b80, {0xaf, 0x5a, 0xba, 0xf2, 0xbc, 0xbe, 0x4c, 0xb9}};
static const IID IID_IPortableDevicePropVariantCollection_ = {0x89b2e422, 0x4f1b, 0x4316, {0xbc, 0xef, 0xa4, 0x4a, 0xfe, 0xa8, 0x3e, 0xb3}};

struct IPortableDeviceManager : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetDevices(LPWSTR* pPnPDeviceIDs, DWORD* pcPnPDeviceIDs) = 0;
    virtual HRESULT STDMETHODCALLTYPE RefreshDeviceList() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFriendlyName(LPCWSTR id, WCHAR* buf, DWORD* cch) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceDescription(LPCWSTR id, WCHAR* buf, DWORD* cch) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceManufacturer(LPCWSTR id, WCHAR* buf, DWORD* cch) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceProperty(LPCWSTR id, LPCWSTR name, BYTE* data, DWORD* cb, DWORD* type) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPrivateDevices(LPWSTR* pPnPDeviceIDs, DWORD* pcPnPDeviceIDs) = 0;
};

struct IPortableDevice : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Open(LPCWSTR pszPnPDeviceID, IPortableDeviceValues* pClientInfo) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommand(DWORD dwFlags, IPortableDeviceValues* pParameters, IPortableDeviceValues** ppResults) = 0;
    virtual HRESULT STDMETHODCALLTYPE Content(IUnknown** ppContent) = 0;
    virtual HRESULT STDMETHODCALLTYPE Capabilities(IUnknown** ppCapabilities) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    virtual HRESULT STDMETHODCALLTYPE Advise(DWORD dwFlags, IUnknown* pCallback, IPortableDeviceValues* pParameters, LPWSTR* ppszCookie) = 0;
    virtual HRESULT STDMETHODCALLTYPE Unadvise(LPCWSTR pszCookie) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPnPDeviceID(LPWSTR* ppszPnPDeviceID) = 0;
};

// Clés WPD (PortableDevice.h).
static const GUID FMTID_COMMON = {0xf0422a9c, 0x5dc8, 0x4440, {0xb5, 0xbd, 0x5d, 0xf2, 0x88, 0x35, 0x65, 0x8a}};
static const GUID FMTID_CLIENT = {0x204d9f0c, 0x2292, 0x4080, {0x9f, 0x42, 0x40, 0x66, 0x4e, 0x70, 0xf8, 0x59}};
static const GUID FMTID_MTP_EXT = {0x4d545058, 0x1a2e, 0x4106, {0xa3, 0x57, 0x77, 0x1e, 0x08, 0x19, 0xfc, 0x56}};

static const PROPERTYKEY KEY_COMMAND_CATEGORY = {FMTID_COMMON, 1001};
static const PROPERTYKEY KEY_COMMAND_ID = {FMTID_COMMON, 1002};
static const PROPERTYKEY KEY_HRESULT = {FMTID_COMMON, 1003};

static const PROPERTYKEY KEY_CLIENT_NAME = {FMTID_CLIENT, 2};
static const PROPERTYKEY KEY_CLIENT_MAJOR = {FMTID_CLIENT, 3};
static const PROPERTYKEY KEY_CLIENT_MINOR = {FMTID_CLIENT, 4};
static const PROPERTYKEY KEY_CLIENT_REVISION = {FMTID_CLIENT, 5};
static const PROPERTYKEY KEY_CLIENT_QOS = {FMTID_CLIENT, 8};
static const PROPERTYKEY KEY_CLIENT_DESIRED_ACCESS = {FMTID_CLIENT, 9};

static const PROPERTYKEY CMD_GET_VENDOR_OPCODES = {FMTID_MTP_EXT, 11};
static const PROPERTYKEY CMD_EXEC_NO_DATA = {FMTID_MTP_EXT, 12};
static const PROPERTYKEY CMD_EXEC_DATA_TO_READ = {FMTID_MTP_EXT, 13};
static const PROPERTYKEY CMD_EXEC_DATA_TO_WRITE = {FMTID_MTP_EXT, 14};
static const PROPERTYKEY CMD_READ_DATA = {FMTID_MTP_EXT, 15};
static const PROPERTYKEY CMD_WRITE_DATA = {FMTID_MTP_EXT, 16};
static const PROPERTYKEY CMD_END_DATA_TRANSFER = {FMTID_MTP_EXT, 17};

static const PROPERTYKEY KEY_OPERATION_CODE = {FMTID_MTP_EXT, 1001};
static const PROPERTYKEY KEY_OPERATION_PARAMS = {FMTID_MTP_EXT, 1002};
static const PROPERTYKEY KEY_RESPONSE_CODE = {FMTID_MTP_EXT, 1003};
static const PROPERTYKEY KEY_VENDOR_OPCODES = {FMTID_MTP_EXT, 1005};
static const PROPERTYKEY KEY_TRANSFER_CONTEXT = {FMTID_MTP_EXT, 1006};
static const PROPERTYKEY KEY_TRANSFER_TOTAL_SIZE = {FMTID_MTP_EXT, 1007};
static const PROPERTYKEY KEY_NUM_BYTES_TO_READ = {FMTID_MTP_EXT, 1008};
static const PROPERTYKEY KEY_NUM_BYTES_READ = {FMTID_MTP_EXT, 1009};
static const PROPERTYKEY KEY_NUM_BYTES_TO_WRITE = {FMTID_MTP_EXT, 1010};
static const PROPERTYKEY KEY_TRANSFER_DATA = {FMTID_MTP_EXT, 1012};

// ---------------------------------------------------------------------------
// Utilitaires
// ---------------------------------------------------------------------------

template <class T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T* operator->() const { return p; }
    T** put() {
        if (p) {
            p->Release();
            p = nullptr;
        }
        return &p;
    }
};

static std::wstring g_log;  // tout ce qui est affiché + détails techniques

static std::string toUtf8(const std::wstring& s) {
    if (s.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], n, nullptr, nullptr);
    return out;
}

static void out(const std::wstring& s) {
    g_log += s;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0, written = 0;
    if (GetConsoleMode(h, &mode)) {
        WriteConsoleW(h, s.c_str(), static_cast<DWORD>(s.size()), &written, nullptr);
    } else {
        std::string u = toUtf8(s);
        WriteFile(h, u.data(), static_cast<DWORD>(u.size()), &written, nullptr);
    }
}

static void logOnly(const std::wstring& s) { g_log += s; }

static std::wstring hex(uint32_t v, int digits) {
    static const wchar_t* d = L"0123456789ABCDEF";
    std::wstring s(static_cast<size_t>(digits), L'0');
    for (int i = digits - 1; i >= 0; i--, v >>= 4) s[static_cast<size_t>(i)] = d[v & 15];
    return L"0x" + s;
}

static std::wstring hexBytes(const std::vector<uint8_t>& data, size_t max = 4096) {
    static const wchar_t* d = L"0123456789abcdef";
    std::wstring s;
    for (size_t i = 0; i < data.size() && i < max; i++) {
        if (i) s += L' ';
        s += d[data[i] >> 4];
        s += d[data[i] & 15];
    }
    if (data.size() > max) s += L" ...";
    return s;
}

static std::wstring grouped(uint32_t v) {
    std::wstring s = std::to_wstring(v);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), L" ");
    return s;
}

static std::wstring padLeft(const std::wstring& s, size_t w) {
    return s.size() >= w ? s : std::wstring(w - s.size(), L' ') + s;
}

static std::wstring padRight(const std::wstring& s, size_t w) {
    return s.size() >= w ? s : s + std::wstring(w - s.size(), L' ');
}

static std::wstring lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

static std::wstring hrText(HRESULT hr) {
    std::wstring s = hex(static_cast<uint32_t>(hr), 8);
    wchar_t* msg = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, static_cast<DWORD>(hr), 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    if (n && msg) {
        std::wstring m(msg, n);
        while (!m.empty() && (m.back() == L'\n' || m.back() == L'\r' || m.back() == L' ')) m.pop_back();
        s += L" (" + m + L")";
    }
    if (msg) LocalFree(msg);
    return s;
}

static std::wstring readLine() {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    wchar_t buf[256];
    DWORD n = 0;
    if (!ReadConsoleW(in, buf, 255, &n, nullptr)) return std::wstring();
    std::wstring s(buf, n);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
    return s;
}

static void waitEnter() {
    out(L"\nAppuyez sur Entrée pour fermer...");
    readLine();
}

static std::wstring nowText(bool forFile) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t buf[64];
    if (forFile)
        swprintf(buf, 64, L"%04u-%02u-%02u %02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    else
        swprintf(buf, 64, L"%02u/%02u/%04u %02u:%02u", t.wDay, t.wMonth, t.wYear, t.wHour, t.wMinute);
    return buf;
}

// ---------------------------------------------------------------------------
// Transport PTP via les commandes « MTP vendor extension » de WPD
// ---------------------------------------------------------------------------

static HRESULT newValues(IPortableDeviceValues** v) {
    return CoCreateInstance(CLSID_PortableDeviceValues_, nullptr, CLSCTX_INPROC_SERVER, IID_IPortableDeviceValues_,
                            reinterpret_cast<void**>(v));
}

static HRESULT sendCommand(IPortableDevice* dev, const PROPERTYKEY& cmd, IPortableDeviceValues* params,
                           IPortableDeviceValues** results) {
    HRESULT hr = params->SetGuidValue(KEY_COMMAND_CATEGORY, cmd.fmtid);
    if (SUCCEEDED(hr)) hr = params->SetUnsignedIntegerValue(KEY_COMMAND_ID, cmd.pid);
    if (FAILED(hr)) return hr;
    hr = dev->SendCommand(0, params, results);
    if (FAILED(hr)) return hr;
    HRESULT cmdHr = S_OK;
    if (*results && SUCCEEDED((*results)->GetErrorValue(KEY_HRESULT, &cmdHr)) && FAILED(cmdHr)) return cmdHr;
    return S_OK;
}

struct PtpResult {
    HRESULT hr = E_FAIL;  // erreur côté Windows / transport
    uint16_t rc = 0;      // code de réponse PTP de l'appareil
    std::vector<uint8_t> data;
    bool ok() const { return SUCCEEDED(hr) && rc == canon::RC_OK; }
};

static std::wstring describe(const PtpResult& r) {
    if (FAILED(r.hr)) return L"erreur Windows " + hrText(r.hr);
    return L"réponse " + hex(r.rc, 4) + L" " + canon::responseName(r.rc);
}

// Une transaction PTP complète : commande, phase de données éventuelle, réponse.
static PtpResult transact(IPortableDevice* dev, uint16_t op, const std::vector<uint32_t>& params,
                          const std::vector<uint8_t>* dataOut, bool dataIn) {
    PtpResult r;
    std::wstring p;
    for (uint32_t v : params) p += (p.empty() ? L"" : L", ") + hex(v, 0 == (v >> 16) ? 4 : 8);
    logOnly(L"    > op " + hex(op, 4) + L" (" + p + L")" +
            (dataOut ? L" données envoyées [" + std::to_wstring(dataOut->size()) + L"] : " + hexBytes(*dataOut) : L"") + L"\r\n");

    Com<IPortableDeviceValues> in;
    Com<IPortableDevicePropVariantCollection> coll;
    r.hr = newValues(in.put());
    if (SUCCEEDED(r.hr))
        r.hr = CoCreateInstance(CLSID_PortableDevicePropVariantCollection_, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IPortableDevicePropVariantCollection_, reinterpret_cast<void**>(coll.put()));
    for (size_t i = 0; SUCCEEDED(r.hr) && i < params.size(); i++) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        pv.vt = VT_UI4;
        pv.ulVal = params[i];
        r.hr = coll->Add(&pv);
    }
    if (SUCCEEDED(r.hr)) r.hr = in->SetUnsignedIntegerValue(KEY_OPERATION_CODE, op);
    if (SUCCEEDED(r.hr)) r.hr = in->SetIPortableDevicePropVariantCollectionValue(KEY_OPERATION_PARAMS, coll.p);
    if (SUCCEEDED(r.hr) && dataOut) r.hr = in->SetUnsignedLargeIntegerValue(KEY_TRANSFER_TOTAL_SIZE, dataOut->size());
    if (FAILED(r.hr)) {
        logOnly(L"    < " + describe(r) + L"\r\n");
        return r;
    }

    const PROPERTYKEY& cmd = dataOut ? CMD_EXEC_DATA_TO_WRITE : (dataIn ? CMD_EXEC_DATA_TO_READ : CMD_EXEC_NO_DATA);
    Com<IPortableDeviceValues> res;
    r.hr = sendCommand(dev, cmd, in.p, res.put());
    if (FAILED(r.hr)) {
        logOnly(L"    < " + describe(r) + L"\r\n");
        return r;
    }

    if (!dataOut && !dataIn) {
        DWORD rc = 0;
        r.hr = res->GetUnsignedIntegerValue(KEY_RESPONSE_CODE, &rc);
        r.rc = static_cast<uint16_t>(rc);
        logOnly(L"    < " + describe(r) + L"\r\n");
        return r;
    }

    LPWSTR ctx = nullptr;
    r.hr = res->GetStringValue(KEY_TRANSFER_CONTEXT, &ctx);
    if (FAILED(r.hr)) {
        logOnly(L"    < " + describe(r) + L" (pas de contexte de transfert)\r\n");
        return r;
    }

    HRESULT dataHr = S_OK;
    if (dataOut) {
        Com<IPortableDeviceValues> w, wr;
        dataHr = newValues(w.put());
        if (SUCCEEDED(dataHr)) dataHr = w->SetStringValue(KEY_TRANSFER_CONTEXT, ctx);
        if (SUCCEEDED(dataHr)) dataHr = w->SetUnsignedIntegerValue(KEY_NUM_BYTES_TO_WRITE, static_cast<ULONG>(dataOut->size()));
        if (SUCCEEDED(dataHr))
            dataHr = w->SetBufferValue(KEY_TRANSFER_DATA, const_cast<BYTE*>(dataOut->data()), static_cast<DWORD>(dataOut->size()));
        if (SUCCEEDED(dataHr)) dataHr = sendCommand(dev, CMD_WRITE_DATA, w.p, wr.put());
    } else {
        ULONGLONG total = 0;
        const bool sizeReported = SUCCEEDED(res->GetUnsignedLargeIntegerValue(KEY_TRANSFER_TOTAL_SIZE, &total));
        const bool unknownSize = !sizeReported || total == 0xFFFFFFFFull || total == 0xFFFFFFFFFFFFFFFFull;
        const DWORD chunkMax = 256 * 1024;
        const size_t hardLimit = 8 * 1024 * 1024;
        while (r.data.size() < hardLimit) {
            ULONGLONG remaining = unknownSize ? chunkMax : total - r.data.size();
            if (remaining == 0) break;
            DWORD want = static_cast<DWORD>(std::min<ULONGLONG>(remaining, chunkMax));
            std::vector<BYTE> buf(want, 0);
            Com<IPortableDeviceValues> rd, rr;
            dataHr = newValues(rd.put());
            if (SUCCEEDED(dataHr)) dataHr = rd->SetStringValue(KEY_TRANSFER_CONTEXT, ctx);
            if (SUCCEEDED(dataHr)) dataHr = rd->SetUnsignedIntegerValue(KEY_NUM_BYTES_TO_READ, want);
            if (SUCCEEDED(dataHr)) dataHr = rd->SetBufferValue(KEY_TRANSFER_DATA, buf.data(), want);
            if (SUCCEEDED(dataHr)) dataHr = sendCommand(dev, CMD_READ_DATA, rd.p, rr.put());
            if (FAILED(dataHr)) break;
            DWORD got = 0;
            rr->GetUnsignedIntegerValue(KEY_NUM_BYTES_READ, &got);
            BYTE* p = nullptr;
            DWORD cb = 0;
            if (got > 0 && SUCCEEDED(rr->GetBufferValue(KEY_TRANSFER_DATA, &p, &cb)) && p)
                r.data.insert(r.data.end(), p, p + std::min(got, cb));
            if (p) CoTaskMemFree(p);
            if (got == 0 || got < want) break;  // fin des données
        }
    }

    // Toujours terminer le transfert pour libérer le contexte et lire la réponse.
    Com<IPortableDeviceValues> e, er;
    HRESULT endHr = newValues(e.put());
    if (SUCCEEDED(endHr)) endHr = e->SetStringValue(KEY_TRANSFER_CONTEXT, ctx);
    if (SUCCEEDED(endHr)) endHr = sendCommand(dev, CMD_END_DATA_TRANSFER, e.p, er.put());
    if (SUCCEEDED(endHr)) {
        DWORD rc = 0;
        endHr = er->GetUnsignedIntegerValue(KEY_RESPONSE_CODE, &rc);
        r.rc = static_cast<uint16_t>(rc);
    }
    CoTaskMemFree(ctx);
    r.hr = FAILED(dataHr) ? dataHr : endHr;

    logOnly(L"    < " + describe(r) +
            (dataIn ? L", données reçues [" + std::to_wstring(r.data.size()) + L"] : " + hexBytes(r.data, 64) : L"") + L"\r\n");
    return r;
}

static std::vector<uint16_t> vendorOpcodes(IPortableDevice* dev, HRESULT& hr) {
    std::vector<uint16_t> ops;
    Com<IPortableDeviceValues> in, res;
    Com<IPortableDevicePropVariantCollection> coll;
    hr = newValues(in.put());
    if (SUCCEEDED(hr)) hr = sendCommand(dev, CMD_GET_VENDOR_OPCODES, in.p, res.put());
    if (SUCCEEDED(hr)) hr = res->GetIPortableDevicePropVariantCollectionValue(KEY_VENDOR_OPCODES, coll.put());
    DWORD n = 0;
    if (SUCCEEDED(hr)) hr = coll->GetCount(&n);
    for (DWORD i = 0; SUCCEEDED(hr) && i < n; i++) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(coll->GetAt(i, &pv)) && pv.vt == VT_UI4) ops.push_back(static_cast<uint16_t>(pv.ulVal));
        PropVariantClear(&pv);
    }
    return ops;
}

// ---------------------------------------------------------------------------
// Appareils
// ---------------------------------------------------------------------------

struct DeviceEntry {
    std::wstring id, name, maker, description;
};

typedef HRESULT(STDMETHODCALLTYPE IPortableDeviceManager::*StringGetter)(LPCWSTR, WCHAR*, DWORD*);

static std::wstring managerString(IPortableDeviceManager* mgr, StringGetter getter, const std::wstring& id) {
    DWORD cch = 0;
    if (FAILED((mgr->*getter)(id.c_str(), nullptr, &cch)) || cch == 0) return std::wstring();
    std::vector<WCHAR> buf(cch + 1, 0);
    if (FAILED((mgr->*getter)(id.c_str(), buf.data(), &cch))) return std::wstring();
    return std::wstring(buf.data());
}

static std::vector<DeviceEntry> listDevices(HRESULT& hr) {
    std::vector<DeviceEntry> list;
    Com<IPortableDeviceManager> mgr;
    hr = CoCreateInstance(CLSID_PortableDeviceManager_, nullptr, CLSCTX_INPROC_SERVER, IID_IPortableDeviceManager_,
                          reinterpret_cast<void**>(mgr.put()));
    if (FAILED(hr)) return list;
    mgr->RefreshDeviceList();
    DWORD count = 0;
    hr = mgr->GetDevices(nullptr, &count);
    if (FAILED(hr) || count == 0) return list;
    std::vector<LPWSTR> ids(count, nullptr);
    hr = mgr->GetDevices(ids.data(), &count);
    if (FAILED(hr)) return list;
    for (DWORD i = 0; i < count; i++) {
        if (!ids[i]) continue;
        DeviceEntry d;
        d.id = ids[i];
        d.name = managerString(mgr.p, &IPortableDeviceManager::GetDeviceFriendlyName, d.id);
        d.maker = managerString(mgr.p, &IPortableDeviceManager::GetDeviceManufacturer, d.id);
        d.description = managerString(mgr.p, &IPortableDeviceManager::GetDeviceDescription, d.id);
        list.push_back(d);
        CoTaskMemFree(ids[i]);
    }
    return list;
}

static bool isCanon(const DeviceEntry& d) {
    return lower(d.name + L" " + d.maker + L" " + d.description + L" " + d.id).find(L"canon") != std::wstring::npos ||
           lower(d.id).find(L"vid_04a9") != std::wstring::npos;  // 04A9 = identifiant USB de Canon
}

static HRESULT openDevice(const std::wstring& id, IPortableDevice** dev) {
    HRESULT hr = S_OK;
    for (int attempt = 0; attempt < 2; attempt++) {
        Com<IPortableDeviceValues> client;
        hr = newValues(client.put());
        if (FAILED(hr)) return hr;
        client->SetStringValue(KEY_CLIENT_NAME, L"Compteur de declenchements");
        client->SetUnsignedIntegerValue(KEY_CLIENT_MAJOR, 1);
        client->SetUnsignedIntegerValue(KEY_CLIENT_MINOR, 0);
        client->SetUnsignedIntegerValue(KEY_CLIENT_REVISION, 0);
        client->SetUnsignedIntegerValue(KEY_CLIENT_QOS, SECURITY_IMPERSONATION);
        if (attempt == 1) client->SetUnsignedIntegerValue(KEY_CLIENT_DESIRED_ACCESS, GENERIC_READ);
        hr = CoCreateInstance(CLSID_PortableDevice_, nullptr, CLSCTX_INPROC_SERVER, IID_IPortableDevice_,
                              reinterpret_cast<void**>(dev));
        if (FAILED(hr)) return hr;
        hr = (*dev)->Open(id.c_str(), client.p);
        if (SUCCEEDED(hr)) return hr;
        (*dev)->Release();
        *dev = nullptr;
        if (hr != E_ACCESSDENIED) return hr;
    }
    return hr;
}

// ---------------------------------------------------------------------------
// Fichiers : journal et historique
// ---------------------------------------------------------------------------

static bool canWriteIn(const std::wstring& dir) {
    std::wstring probe = dir + L"\\.test-ecriture.tmp";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

static std::wstring outputDir() {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::wstring dir(path, n);
        size_t slash = dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) dir.resize(slash);
        std::wstring low = lower(dir);
        bool temp = low.find(L"\\temp\\") != std::wstring::npos || low.find(L"\\tmp\\") != std::wstring::npos;
        if (!temp && canWriteIn(dir)) return dir;
    }
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, path))) return path;
    return L".";
}

static bool writeUtf8File(const std::wstring& file, const std::wstring& text, bool append) {
    HANDLE h = CreateFileW(file.c_str(), append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string u;
    LARGE_INTEGER size = {};
    GetFileSizeEx(h, &size);
    if (size.QuadPart == 0) u = "\xEF\xBB\xBF";  // BOM UTF-8 pour Excel / Bloc-notes
    u += toUtf8(text);
    DWORD written = 0;
    BOOL ok = WriteFile(h, u.data(), static_cast<DWORD>(u.size()), &written, nullptr);
    CloseHandle(h);
    return ok && written == u.size();
}

static std::wstring readUtf8File(const std::wstring& file) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::wstring();
    LARGE_INTEGER size = {};
    GetFileSizeEx(h, &size);
    std::string u(static_cast<size_t>(std::min<LONGLONG>(size.QuadPart, 4 * 1024 * 1024)), '\0');
    DWORD got = 0;
    if (!u.empty()) ReadFile(h, &u[0], static_cast<DWORD>(u.size()), &got, nullptr);
    CloseHandle(h);
    u.resize(got);
    if (u.size() >= 3 && u.compare(0, 3, "\xEF\xBB\xBF") == 0) u.erase(0, 3);
    if (u.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, u.data(), static_cast<int>(u.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u.data(), static_cast<int>(u.size()), &w[0], n);
    return w;
}

static std::vector<std::wstring> split(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> parts;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == sep) {
            parts.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return parts;
}

struct HistoryEntry {
    std::wstring date;
    uint32_t shutter = 0;
    bool found = false;
};

// Dernière lecture enregistrée pour ce boîtier (même modèle et même n° de série).
static HistoryEntry lastReading(const std::wstring& csv, const std::wstring& model, const std::wstring& serial) {
    HistoryEntry last;
    std::wstring text = readUtf8File(csv);
    for (const std::wstring& rawLine : split(text, L'\n')) {
        std::wstring line = rawLine;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        std::vector<std::wstring> f = split(line, L';');
        if (f.size() < 5 || f[1] != model || f[2] != serial || f[4].empty() || f[4].size() > 9) continue;
        bool digits = std::all_of(f[4].begin(), f[4].end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; });
        if (!digits) continue;
        last.date = f[0];
        last.shutter = static_cast<uint32_t>(std::stoul(f[4]));
        last.found = true;
    }
    return last;
}

// ---------------------------------------------------------------------------
// Programme principal
// ---------------------------------------------------------------------------

static const wchar_t* LINE = L"==============================================================\r\n";

static void printChecklist() {
    out(L"\r\nVérifiez :\r\n"
        L"  1. L'appareil est allumé et une carte mémoire est insérée.\r\n"
        L"  2. Le Wi-Fi / NFC de l'appareil est DÉSACTIVÉ (sinon l'USB est coupé).\r\n"
        L"  3. Le câble USB est un câble de données, branché directement sur le PC (pas de hub).\r\n"
        L"  4. EOS Utility, l'application Photos et toute fenêtre d'import sont fermés.\r\n"
        L"  5. Débranchez / rebranchez le câble, attendez 5 secondes, relancez le programme.\r\n");
}

struct Reading {
    bool ok = false;
    std::wstring method;
    uint32_t values[canon::COUNTER_COUNT] = {};
    bool valueOk[canon::COUNTER_COUNT] = {};
    std::vector<uint8_t> raw[canon::COUNTER_COUNT];
};

static int run() {
    out(LINE);
    out(L"  COMPTEUR DE DÉCLENCHEMENTS - Canon EOS            v" + std::wstring(APP_VERSION) + L"\r\n");
    out(LINE);
    logOnly(L"Date : " + nowText(true) + L"\r\n");

    // 1. Recherche de l'appareil -------------------------------------------
    out(L"\r\n[1/4] Recherche de l'appareil photo...\r\n");
    HRESULT hr = S_OK;
    std::vector<DeviceEntry> devices = listDevices(hr);
    for (const auto& d : devices) logOnly(L"    appareil WPD : " + d.name + L" | " + d.maker + L" | " + d.description + L" | " + d.id + L"\r\n");
    if (FAILED(hr)) out(L"      Erreur Windows : " + hrText(hr) + L"\r\n");

    std::vector<DeviceEntry> canons;
    for (const auto& d : devices)
        if (isCanon(d)) canons.push_back(d);

    if (canons.empty()) {
        if (devices.empty()) {
            out(L"      Aucun appareil photo détecté.\r\n");
        } else {
            out(L"      Aucun appareil Canon détecté. Appareils vus par Windows :\r\n");
            for (const auto& d : devices) out(L"        - " + d.name + (d.maker.empty() ? L"" : L" (" + d.maker + L")") + L"\r\n");
        }
        printChecklist();
        return 2;
    }

    size_t choice = 0;
    if (canons.size() > 1) {
        out(L"      Plusieurs appareils Canon détectés :\r\n");
        for (size_t i = 0; i < canons.size(); i++) out(L"        " + std::to_wstring(i + 1) + L". " + canons[i].name + L"\r\n");
        out(L"      Numéro de l'appareil à lire : ");
        std::wstring s = readLine();
        size_t n = 0;
        for (wchar_t c : s)
            if (c >= L'0' && c <= L'9') n = n * 10 + static_cast<size_t>(c - L'0');
        if (n >= 1 && n <= canons.size()) choice = n - 1;
    }
    const DeviceEntry& target = canons[choice];
    out(L"      Trouvé : " + target.name + L"\r\n");

    // 2. Connexion et identification ---------------------------------------
    out(L"\r\n[2/4] Connexion...\r\n");
    Com<IPortableDevice> dev;
    hr = openDevice(target.id, dev.put());
    if (FAILED(hr)) {
        out(L"      Impossible d'ouvrir l'appareil : " + hrText(hr) + L"\r\n");
        printChecklist();
        return 3;
    }

    logOnly(L"  GetDeviceInfo :\r\n");
    canon::DeviceInfo info;
    bool haveInfo = false;
    PtpResult di = transact(dev.p, canon::OP_GET_DEVICE_INFO, {}, nullptr, true);
    if (di.ok()) {
        try {
            info = canon::parseDeviceInfo(di.data);
            haveInfo = true;
        } catch (const std::exception& e) {
            logOnly(L"    DeviceInfo illisible : " + std::wstring(e.what(), e.what() + strlen(e.what())) + L"\r\n");
        }
    }
    HRESULT vhr = S_OK;
    std::vector<uint16_t> vendorOps = vendorOpcodes(dev.p, vhr);
    {
        std::wstring s;
        for (uint16_t o : vendorOps) s += hex(o, 4) + L" ";
        logOnly(L"  Opcodes constructeur (WPD) : " + (SUCCEEDED(vhr) ? s : L"indisponible " + hrText(vhr)) + L"\r\n");
    }

    std::wstring model = haveInfo && !info.model.empty() ? info.model : target.name;
    std::wstring serial = haveInfo ? info.serial : L"";
    out(L"      Modèle   : " + model + L"\r\n");
    if (haveInfo) {
        out(L"      Firmware : " + info.version + L"\r\n");
        out(L"      N° série : " + (serial.empty() ? std::wstring(L"(non communiqué)") : serial) + L"\r\n");
    }

    // 3. Lecture du compteur -----------------------------------------------
    out(L"\r\n[3/4] Lecture du compteur...\r\n");
    Reading reading;

    // Méthode 1 : propriété standard 0xD1AC (anciens boîtiers).
    logOnly(L"  Méthode 1 : GetDevicePropValue(0xD1AC)\r\n");
    PtpResult legacy = transact(dev.p, canon::OP_GET_DEVICE_PROP_VALUE, {canon::PROP_SHUTTER_COUNTER}, nullptr, true);
    uint32_t legacyValue = 0;
    if (legacy.ok() && canon::decodeU32(legacy.data, legacyValue) && legacyValue > 0) {
        reading.ok = true;
        reading.method = L"propriété PTP 0xD1AC (ShutterCounter)";
        reading.values[0] = legacyValue;
        reading.valueOk[0] = true;
        reading.raw[0] = legacy.data;
        out(L"      Méthode 1 (propriété 0xD1AC) : OK\r\n");
    } else {
        out(L"      Méthode 1 (propriété 0xD1AC) : non disponible (normal à partir du DIGIC 6, ex. 80D)\r\n");
    }

    // Méthode 2 : canal usine Canon (DIGIC 6 et plus).
    if (!reading.ok) {
        bool advertised = (haveInfo && info.supports(canon::OP_FACTORY_SEND) && info.supports(canon::OP_FACTORY_RECV)) ||
                          (std::find(vendorOps.begin(), vendorOps.end(), canon::OP_FACTORY_SEND) != vendorOps.end() &&
                           std::find(vendorOps.begin(), vendorOps.end(), canon::OP_FACTORY_RECV) != vendorOps.end());
        bool listKnown = haveInfo || (SUCCEEDED(vhr) && !vendorOps.empty());
        bool go = advertised;
        if (!advertised && !listKnown) {
            out(L"      Impossible de vérifier que l'appareil gère la méthode 2.\r\n"
                L"      La tenter quand même ? (lecture seule) [o/N] : ");
            std::wstring a = lower(readLine());
            go = !a.empty() && (a[0] == L'o' || a[0] == L'y');
        }
        if (!go) {
            out(L"      Méthode 2 (canal usine) : non proposée par cet appareil.\r\n");
        } else {
            logOnly(L"  Méthode 2 : canal usine 0x9052/0x9053\r\n");
            std::vector<uint8_t> open = canon::monOpen();
            PtpResult o = transact(dev.p, canon::OP_FACTORY_SEND, {0, 0}, &open, false);
            if (!o.ok()) {
                out(L"      Méthode 2 (canal usine) : refusée - " + describe(o) + L"\r\n");
            } else {
                for (size_t i = 0; i < canon::COUNTER_COUNT; i++) {
                    const canon::Counter& c = canon::COUNTERS[i];
                    std::vector<uint8_t> cmd = canon::monReadAndGetData(c.address, c.length);
                    PtpResult s = transact(dev.p, canon::OP_FACTORY_SEND, {0, 1}, &cmd, false);
                    if (!s.ok()) {
                        logOnly(L"    lecture " + hex(c.address, 4) + L" refusée : " + describe(s) + L"\r\n");
                        continue;
                    }
                    PtpResult rcv = transact(dev.p, canon::OP_FACTORY_RECV, {0, 0, 1}, nullptr, true);
                    if (!rcv.ok()) {
                        logOnly(L"    réponse " + hex(c.address, 4) + L" illisible : " + describe(rcv) + L"\r\n");
                        continue;
                    }
                    reading.raw[i] = rcv.data;
                    reading.valueOk[i] = rcv.data.size() == c.length && canon::decodeCounter(rcv.data, reading.values[i]);
                }
                std::vector<uint8_t> close = canon::monClose();
                PtpResult cl = transact(dev.p, canon::OP_FACTORY_SEND, {0, 0}, &close, false);
                if (!cl.ok()) logOnly(L"    MonClose : " + describe(cl) + L"\r\n");
                reading.ok = reading.valueOk[0];
                reading.method = L"canal usine Canon, mémoire MPU 0x1001";
                out(std::wstring(L"      Méthode 2 (canal usine) : ") + (reading.ok ? L"OK" : L"échec") + L"\r\n");
            }
        }
    }
    dev->Close();

    // 4. Résultat ----------------------------------------------------------
    out(L"\r\n[4/4] Résultat\r\n\r\n");
    std::wstring dir = outputDir();
    std::wstring logFile = dir + L"\\journal-compteur.txt";
    std::wstring csvFile = dir + L"\\historique-compteur.csv";

    if (!reading.ok) {
        out(L"      Le compteur n'a pas pu être lu sur cet appareil.\r\n");
        out(L"      Envoyez le fichier journal ci-dessous pour diagnostic.\r\n");
        printChecklist();
    } else {
        out(LINE);
        out(L"  " + model + L"\r\n");
        out(LINE);
        size_t shown = reading.method.find(L"0xD1AC") != std::wstring::npos ? 1 : canon::COUNTER_COUNT;
        for (size_t i = 0; i < shown; i++) {
            std::wstring v = reading.valueOk[i] ? grouped(reading.values[i]) : L"illisible";
            out(L"  " + padRight(canon::COUNTERS[i].label, 28) + L":" + padLeft(v, 10) + L"\r\n");
        }
        out(LINE);
        out(L"  Méthode : " + reading.method + L"\r\n");
        for (size_t i = 0; i < shown; i++)
            if (!reading.raw[i].empty()) out(L"  Brut " + (shown == 1 ? std::wstring(L"0xD1AC") : hex(canon::COUNTERS[i].address, 4)) + L" : " + hexBytes(reading.raw[i]) + L"\r\n");

        // Contrôles de cohérence.
        if (shown > 1) {
            if (reading.raw[0].size() >= 1 && reading.raw[0][0] != 0)
                out(L"  ATTENTION : octet de poids fort non nul (" + hex(reading.raw[0][0], 2) +
                    L"). Si l'appareil dépasse 65 535 déclenchements, la valeur réelle\r\n"
                    L"  serait " + grouped((static_cast<uint32_t>(reading.raw[0][0]) << 16) | reading.values[0]) + L". À confirmer avec le test ci-dessous.\r\n");
            if (reading.valueOk[1] && reading.values[1] > reading.values[0])
                out(L"  ATTENTION : compteur miroir > obturateur, ordre des adresses à confirmer.\r\n");
        }

        // Comparaison avec la lecture précédente.
        HistoryEntry prev = lastReading(csvFile, model, serial);
        if (prev.found) {
            long long delta = static_cast<long long>(reading.values[0]) - static_cast<long long>(prev.shutter);
            out(L"\r\n  Lecture précédente (" + prev.date + L") : " + grouped(prev.shutter) + L"  ->  écart : " +
                (delta >= 0 ? L"+" : L"") + std::to_wstring(delta) + L"\r\n");
        }
        out(L"\r\n  Pour vérifier la lecture : prenez exactement 5 photos, puis relancez\r\n"
            L"  le programme. L'écart affiché doit être exactement +5.\r\n");

        // Historique CSV : date;modele;serie;methode;obturateur;miroir;total
        std::wstring row = nowText(false) + L";" + model + L";" + serial + L";" + reading.method + L";" +
                           std::to_wstring(reading.values[0]) + L";" +
                           (shown > 1 && reading.valueOk[1] ? std::to_wstring(reading.values[1]) : L"") + L";" +
                           (shown > 2 && reading.valueOk[2] ? std::to_wstring(reading.values[2]) : L"") + L"\r\n";
        bool fresh = readUtf8File(csvFile).empty();
        if (fresh) row = L"date;modele;serie;methode;obturateur;miroir;total\r\n" + row;
        if (writeUtf8File(csvFile, row, true)) out(L"\r\n  Historique : " + csvFile + L"\r\n");
    }

    if (writeUtf8File(logFile, g_log, false))
        out(L"  Journal    : " + logFile + L"\r\n");
    else
        out(L"  (journal non enregistré dans " + dir + L")\r\n");

    return reading.ok ? 0 : 4;
}

int wmain() {
    SetConsoleTitleW(L"Compteur de déclenchements - Canon EOS");
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        out(L"Initialisation COM impossible : " + hrText(hr) + L"\r\n");
        waitEnter();
        return 1;
    }
    int code = 1;
    try {
        code = run();
    } catch (const std::exception& e) {
        out(L"\r\nErreur inattendue : " + std::wstring(e.what(), e.what() + strlen(e.what())) + L"\r\n");
    }
    CoUninitialize();
    waitEnter();
    return code;
}
