# Injector & Ejector

A DLL injector and ejector for Windows processes. Written in C++ using the Win32 API, with no external frameworks.

<p align="center">
  <img src="assets/preview.png" alt="App Preview" width="500"/>
</p>

## Features
* **Injection:** Select a target process from the dropdown and inject a `.dll` into its memory.
* **Ejection:** View loaded modules within a selected process and unload them via a remote thread.
* **List Updates:** Process and module lists refresh automatically every 150ms. The UI and dropdown menu do not freeze during these updates.
* **Privilege Escalation:** Automatically requests and enables `SeDebugPrivilege` and other required system token privileges on startup.

## Warning
> [!WARNING]
> Use at your own risk. Injecting into critical system processes will cause a Blue Screen of Death (BSOD) or system freeze. Injecting into protected multiplayer games will result in permanent anti-cheat bans.

## Compilation
Compile as a standard C++ project in Visual Studio. The code requires `comctl32.lib` to render process icons in the dropdown (the v6 manifest is already defined in the source).
