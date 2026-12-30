#pragma once

// Puts SteadyStream.h's stand-in in XAudio 2.7's way: XAudio asks Windows for the list of sound devices through one import
// (ole32's CoCreateInstance), and only there. No game or CommonLib code, so a test program can use it too.

#include "SteadyStream.h"

#include <string_view>

namespace SteadySound
{
	namespace HookDetail
	{
		using Create = HRESULT(STDAPICALLTYPE*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);

		inline Create                                  original{ nullptr };  // what XAudio's import held
		inline std::function<void(const std::string&)> log;

		inline HRESULT NewDevices(IMMDeviceEnumerator** a_out)
		{
			return original(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(a_out));
		}

		inline HRESULT STDAPICALLTYPE CreateInstance(REFCLSID a_class, LPUNKNOWN a_outer, DWORD a_context, REFIID a_id, LPVOID* a_out)
		{
			const auto result = original(a_class, a_outer, a_context, a_id, a_out);
			if (SUCCEEDED(result) && a_out && *a_out && a_class == __uuidof(MMDeviceEnumerator) && a_id == __uuidof(IMMDeviceEnumerator)) {
				ComPtr<IMMDeviceEnumerator> devices;
				devices.Attach(static_cast<IMMDeviceEnumerator*>(*a_out));
				*a_out = static_cast<IMMDeviceEnumerator*>(new Devices({ .devices = &NewDevices, .log = log }, std::move(devices)));
			}
			return result;
		}
	}

	// The place in a_module's import table that holds a function's address, or null.
	inline void** ImportSlot(HMODULE a_module, std::string_view a_library, std::string_view a_function)
	{
		const auto base = reinterpret_cast<std::byte*>(a_module);
		const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
		if (!a_module || dos->e_magic != IMAGE_DOS_SIGNATURE) {
			return nullptr;
		}
		const auto  nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
		const auto& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (nt->Signature != IMAGE_NT_SIGNATURE || imports.VirtualAddress == 0) {
			return nullptr;
		}
		for (auto one = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress); one->Name != 0; ++one) {
			if (one->OriginalFirstThunk == 0 || _strnicmp(reinterpret_cast<const char*>(base + one->Name), a_library.data(), a_library.size()) != 0) {
				continue;
			}
			auto name = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + one->OriginalFirstThunk);
			auto slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + one->FirstThunk);
			for (; name->u1.AddressOfData != 0; ++name, ++slot) {
				if (!IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal) &&
					a_function == reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData)->Name) {
					return reinterpret_cast<void**>(&slot->u1.Function);
				}
			}
		}
		return nullptr;
	}

	// Before XAudio makes its engine. False when a_xaudio imports no CoCreateInstance: nothing is changed then.
	inline bool Hook(HMODULE a_xaudio, std::function<void(const std::string&)> a_log)
	{
		if (HookDetail::original) {
			return true;
		}
		const auto slot = ImportSlot(a_xaudio, "ole32.dll", "CoCreateInstance");
		DWORD      before = 0;
		if (!slot || !*slot || !VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &before)) {
			return false;
		}
		HookDetail::log = std::move(a_log);
		HookDetail::original = reinterpret_cast<HookDetail::Create>(*slot);
		InterlockedExchangePointer(slot, reinterpret_cast<void*>(&HookDetail::CreateInstance));
		VirtualProtect(slot, sizeof(*slot), before, &before);
		return true;
	}
}
