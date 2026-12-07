"""System DLL classification used by the release verifiers."""

from __future__ import annotations

import re

# Imports from these images are part of Windows itself, not redistributed
# dependencies. The verifier also accepts any DLL present in System32, so this
# set only has to cover forwarders and API-set contracts that are not regular
# files on disk.
_WINDOWS_SYSTEM_DLLS = frozenset(
    name.lower()
    for name in (
        "advapi32.dll", "avrt.dll", "bcrypt.dll", "cabinet.dll", "cfgmgr32.dll",
        "combase.dll", "comctl32.dll", "comdlg32.dll", "crypt32.dll", "d3d11.dll",
        "d3d12.dll", "d3d9.dll", "d3dcompiler_47.dll", "dwmapi.dll", "dxgi.dll",
        "dxva2.dll", "gdi32.dll", "gdiplus.dll", "imm32.dll", "ksuser.dll",
        "kernel32.dll", "mf.dll", "mfplat.dll", "mfreadwrite.dll",
        "mfsensorgroup.dll", "mfuuid.dll", "msdmo.dll", "ntdll.dll", "ole32.dll",
        "oleaut32.dll", "powrprof.dll", "propsys.dll", "psapi.dll", "rpcrt4.dll",
        "secur32.dll", "setupapi.dll", "shcore.dll", "shell32.dll", "shlwapi.dll",
        "user32.dll", "userenv.dll", "uuid.dll", "uxtheme.dll", "version.dll",
        "vulkan-1.dll", "winhttp.dll", "wininet.dll", "winmm.dll", "ws2_32.dll",
        "wtsapi32.dll", "xinput1_4.dll",
    )
)


def is_windows_system_dll(name: str) -> bool:
    """True for Windows API sets, forwarders and other inbox images."""
    lowered = name.strip().lower()
    if not lowered:
        return False
    return (
        lowered in _WINDOWS_SYSTEM_DLLS
        or lowered.startswith("api-ms-win-")
        or re.fullmatch(r"ext-ms-.*", lowered) is not None
    )
