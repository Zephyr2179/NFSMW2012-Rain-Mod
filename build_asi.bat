@echo off
echo Compiling NFSMW2012_Rain.asi (32-bit x86)...
where cl >nul 2>&1
if %errorlevel%==0 (
    cl /O2 /LD dllmain.cpp /Fe:NFSMW2012_Rain.asi user32.lib gdi32.lib d3d11.lib dxgi.lib d3dcompiler.lib
    goto :done
)
where g++ >nul 2>&1
if %errorlevel%==0 (
    g++ -O2 -shared dllmain.cpp -o NFSMW2012_Rain.asi -ld3d11 -ldxgi -ld3dcompiler -luser32 -lgdi32 -static-libgcc -static-libstdc++
    goto :done
)
echo [ERROR] Put mingw32\bin in PATH or run g++.exe directly!
:done
pause
