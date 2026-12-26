// Which output the game plays through on Windows, and the one it must not: a game controller.
//
// WHY. A DualSense on a USB cable is also a sound card, and Windows can make it the default
// output as soon as it is connected. SDL follows the default, so the game went silent: the
// pad's speaker is not something a player hears the game from.
//
// HOW. While the default output is a PlayStation pad, name another one: the default from
// before the pad, if this run saw it, or else the best of what is connected (speakers and
// headphones ahead of a monitor's HDMI sound, which may have no speakers behind it). Any
// other default is the player's choice and is followed. The Windows setting is not touched.
//
// CZ_PAD_SPEAKER=1 lets the pad have the sound: the control arm, and the way to play through
// headphones plugged into the pad.
#include "audio_route_win.h"

#include <windows.h>

// The COM headers still spell pointers `FAR *` and `NEAR *`; windows.h makes those `far`
// and `near`, and win_compat.h has taken both away.
#undef FAR
#undef NEAR
#define FAR
#define NEAR
#include <initguid.h>   // before the two below: it makes them define their GUIDs here
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <objbase.h>
#include <wrl/client.h>

#include <cstdlib>

using Microsoft::WRL::ComPtr;

namespace {

struct Endpoint
{
    std::wstring id;
    std::wstring name;   // the friendly name, which is also SDL's name for it
    UINT form = UnknownFormFactor;
};

bool Read(IMMDevice* dev, Endpoint& out)
{
    LPWSTR id = nullptr;
    if (FAILED(dev->GetId(&id)))
        return false;
    out.id = id;
    CoTaskMemFree(id);

    ComPtr<IPropertyStore> props;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &props)))
        return false;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
        out.name = v.pwszVal;
    PropVariantClear(&v);
    if (SUCCEEDED(props->GetValue(PKEY_AudioEndpoint_FormFactor, &v)) && v.vt == VT_UI4)
        out.form = v.ulVal;
    PropVariantClear(&v);
    return !out.name.empty();
}

// A DualShock 4 calls itself only "Wireless Controller", which an Xbox pad's name contains.
// An Xbox pad has an output only while a headset is plugged into it, so it keeps the sound.
bool IsPad(const Endpoint& e)
{
    const auto has = [&](const wchar_t* s) { return e.name.find(s) != std::wstring::npos; };
    return has(L"DualSense") || has(L"DualShock") ||
           (has(L"Wireless Controller") && !has(L"Xbox"));
}

int Rank(const Endpoint& e)
{
    switch (e.form)
    {
    case Speakers:
    case Headphones:
    case Headset:
        return 2;
    case LineLevel:
        return 1;
    default:
        return 0;
    }
}

std::string Utf8(const std::wstring& w)
{
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0,
                                      nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string Pick()
{
    static std::wstring lastGoodId;   // the default output before a pad took its place

    ComPtr<IMMDeviceEnumerator> all;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&all))))
        return {};
    ComPtr<IMMDevice> dev;
    Endpoint def;
    // eConsole is the role SDL opens.
    if (FAILED(all->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !Read(dev.Get(), def))
        return {};
    if (!IsPad(def))
    {
        lastGoodId = def.id;
        return {};
    }

    ComPtr<IMMDeviceCollection> list;
    UINT count = 0;
    if (FAILED(all->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list)) ||
        FAILED(list->GetCount(&count)))
        return {};
    Endpoint best;
    int bestRank = -1;
    for (UINT i = 0; i < count; i++)
    {
        ComPtr<IMMDevice> d;
        Endpoint e;
        if (FAILED(list->Item(i, &d)) || !Read(d.Get(), e) || IsPad(e))
            continue;
        const int rank = e.id == lastGoodId ? 3 : Rank(e);
        if (rank > bestRank)
        {
            best = e;
            bestRank = rank;
        }
    }
    return Utf8(best.name);   // empty when the pad is the only output: better than none
}

} // namespace

std::string AudioRoute_Pick()
{
    static const bool allowPad = getenv("CZ_PAD_SPEAKER") != nullptr;
    if (allowPad)
        return {};
    // The first call comes from a guest thread, whose COM state is not ours to assume.
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string name = Pick();
    if (SUCCEEDED(co))
        CoUninitialize();
    return name;
}
