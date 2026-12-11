# NFSMW2012 Rain Mod (`NFSMW2012_Rain.asi`)

3D-дождь на DirectX 11 для **Need for Speed: Most Wanted (2012)** в формате `.asi`-плагина с встроенным меню настройки в реальном времени (`Rain VFX Studio`), каплями на земле и звуком дождя.

## Возможности
- **3D-капли дождя (DX11):** физика падения, ветер, растяжение шлейфа от скорости машины (`MaxDriveSpeed`, `StreakSeconds`), настройка цвета и прозрачности.
- **Брызги на асфальте (`SplashesEnabled`):** анимированные всплески капель на уровне дороги (`GroundY`, `SplashOpacity`).
- **Встроенное меню (`F10`):** изменение всех параметров на лету мышкой или с клавиатуры + сохранение в `NFSMW2012_Rain.ini` (`F12`).
- **Звук дождя:** поддержка `rain.wav` с регулировкой громкости (`SoundVolume`) и автоматическим скрытием на экранах загрузки (`HideOnLoading`).

## Управление в игре
- `F10` — открыть / закрыть меню настройки **Rain VFX Studio**
- `F9` — быстро включить / выключить дождь
- `F12` — сохранить настройки в `NFSMW2012_Rain.ini`

## Сборка из исходников (Windows, x86 32-bit)
Запустите `build_asi.bat` (поддерживаются **MinGW-w64 32-bit `g++`** и **MSVC `cl`**) или выполните вручную:
```bat
g++ -O2 -shared dllmain.cpp -o NFSMW2012_Rain.asi -ld3d11 -ldxgi -ld3dcompiler -luser32 -lgdi32 -static-libgcc -static-libstdc++
```

## Установка готового мода
1. Установите любой ASI Loader для NFS Most Wanted 2012 (например, **Ultimate ASI Loader** в папку с игрой).
2. Скопируйте `NFSMW2012_Rain.asi` и `NFSMW2012_Rain.ini` в папку с `NFS13.exe` (или в папку `scripts/`).
3. *(Опционально)* Положите файл `rain.wav` рядом с `.asi` для звука дождя.
