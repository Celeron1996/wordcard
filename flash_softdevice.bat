@echo off
setlocal

rem Flash S112 SoftDevice with a true J-Link mass erase.
rem This is needed because the normal nRF52 flash algorithm refuses to
rem overwrite the protected SoftDevice/MBR area. It erases the whole chip,
rem so the application must be downloaded again afterwards.

set "SDK=C:\Nordic-semiconductor\nRF5_SDK_17.1.1_8173c8a"
set "SD_HEX=%SDK%\components\softdevice\s112\hex\s112_nrf52_7.2.0_softdevice.hex"

set "JLINK=C:\Program Files\SEGGER\JLink_V848\JLink.exe"
if not exist "%JLINK%" (
    for /d %%D in ("C:\Program Files\SEGGER\JLink_V*") do (
        if exist "%%D\JLink.exe" set "JLINK=%%D\JLink.exe"
    )
)

if not exist "%JLINK%" (
    echo [ERROR] J-Link Commander not found.
    echo         Expected: C:\Program Files\SEGGER\JLink_V848\JLink.exe
    pause
    exit /b 1
)

if not exist "%SD_HEX%" (
    echo [ERROR] SoftDevice hex not found:
    echo         %SD_HEX%
    pause
    exit /b 1
)

set "SCRIPT=%TEMP%\wordcard_flash_s112.jlink"
>  "%SCRIPT%" echo r
>> "%SCRIPT%" echo h
>> "%SCRIPT%" echo Erase
>> "%SCRIPT%" echo loadfile "%SD_HEX%"
>> "%SCRIPT%" echo r
>> "%SCRIPT%" echo g
>> "%SCRIPT%" echo q

echo.
echo Erasing chip and programming:
echo   %SD_HEX%
echo.
"%JLINK%" -device nRF52832_xxAA -if SWD -speed 4000 -autoconnect 1 -CommanderScript "%SCRIPT%"

echo.
echo Done. The whole chip was erased, so now download the application target
echo ("wordcard") again from Keil.
pause
