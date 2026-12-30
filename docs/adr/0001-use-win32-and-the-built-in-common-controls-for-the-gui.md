# Use Win32 and the built-in common controls for the GUI

ProcessScope needs one window with a live table. We build it with plain Win32 and the built-in common controls, with WIL for handles and errors, instead of WinUI 3. An unpackaged WinUI 3 program must load the [Windows App SDK runtime](https://learn.microsoft.com/en-us/windows/windows-app-sdk/api/win32/mddbootstrap/nf-mddbootstrap-mddbootstrapinitialize2) before it can use it, while Win32 needs nothing beyond Windows and the SDK we already build with. Learning native Windows development is also a goal of the project.

**Consequences:** layout, display scaling, text size and accessible names are our own code. Windows documents no dark mode for common controls, so dark mode relies on undocumented theme names and falls back to light.
