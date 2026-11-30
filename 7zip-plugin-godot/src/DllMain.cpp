// DllMain.cpp -- exports required by 7-Zip for an external format plugin.

#include "Common/MyWindows.h"
#include "Common/MyInitGuid.h" // defines the IID_* GUIDs in this translation unit only
#include "Common/MyCom.h"

#include "Archive/IArchive.h"
#include "IPassword.h" // defines IID_ICryptoGetTextPassword here (INITGUID TU)

#include "PckHandler.h"

#include <cstring>

// {23170F69-40C1-278A-1000-000110F70000}
const GUID kPckClsid = { 0x23170F69, 0x40C1, 0x278A,
    { 0x10, 0x00, 0x00, 0x01, 0x10, kPckHandlerId, 0x00, 0x00 } };

const unsigned char kPckSignature[4] = { 'G', 'D', 'P', 'C' };

static void SetBstr(PROPVARIANT *value, const wchar_t *s)
{
    value->vt = VT_BSTR;
    value->bstrVal = ::SysAllocString(s);
}

static void SetBool(PROPVARIANT *value, bool v)
{
    value->vt = VT_BOOL;
    value->boolVal = v ? VARIANT_TRUE : VARIANT_FALSE;
}

STDAPI CreateObject(const GUID *clsid, const GUID *iid, void **outObject)
{
    *outObject = NULL;
    if (std::memcmp(iid, &IID_IInArchive, sizeof(GUID)) != 0)
        return E_NOINTERFACE;
    if (std::memcmp(clsid, &kPckClsid, sizeof(GUID)) != 0)
        return CLASS_E_CLASSNOTAVAILABLE;

    CMyComPtr<IInArchive> arc = CreatePckHandler();
    *outObject = arc.Detach();
    return S_OK;
}

STDAPI GetNumberOfFormats(UInt32 *numFormats)
{
    *numFormats = 1;
    return S_OK;
}

STDAPI GetHandlerProperty2(UInt32 formatIndex, PROPID propID, PROPVARIANT *value)
{
    if (formatIndex != 0)
        return E_INVALIDARG;

    ::VariantClear((VARIANTARG *)value);

    switch (propID)
    {
        case NArchive::NHandlerPropID::kName:
            SetBstr(value, L"Godot PCK");
            break;
        case NArchive::NHandlerPropID::kClassID:
            value->vt = VT_BSTR;
            value->bstrVal = ::SysAllocStringByteLen((const char *)&kPckClsid, sizeof(GUID));
            break;
        case NArchive::NHandlerPropID::kExtension:
            SetBstr(value, L"pck");
            break;
        case NArchive::NHandlerPropID::kUpdate:
            SetBool(value, false);
            break;
        case NArchive::NHandlerPropID::kKeepName:
            SetBool(value, false);
            break;
        case NArchive::NHandlerPropID::kSignature:
            value->vt = VT_BSTR;
            value->bstrVal = ::SysAllocStringByteLen((const char *)kPckSignature, sizeof(kPckSignature));
            break;
        default:
            break;
    }
    return S_OK;
}

STDAPI GetHandlerProperty(PROPID propID, PROPVARIANT *value)
{
    return GetHandlerProperty2(0, propID, value);
}
