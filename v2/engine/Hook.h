#pragma once

#include <Windows.h>
#include <cstdint>

namespace Hook
{
	// ---- calling engine functions by absolute address -------------------------------------------
	// These are plain function-pointer casts; no engine state is touched.
	template <typename Ret, typename C, typename... Args>
	Ret CallClassMethod(unsigned long address, C self, Args... args)
	{
		return (reinterpret_cast<Ret(__thiscall*)(C, Args...)>(address))(self, args...);
	}

	template <typename Ret, typename... Args>
	Ret CallCdeclMethod(unsigned long address, Args... args)
	{
		return (reinterpret_cast<Ret(__cdecl*)(Args...)>(address))(args...);
	}

	template <typename Ret, typename... Args>
	Ret CallStdMethod(unsigned long address, Args... args)
	{
		return (reinterpret_cast<Ret(__stdcall*)(Args...)>(address))(args...);
	}

	template <typename Ret, typename... Args>
	Ret CallFastCallMethod(unsigned long address, Args... args)
	{
		return (reinterpret_cast<Ret(__fastcall*)(Args...)>(address))(args...);
	}

}
