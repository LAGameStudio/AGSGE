@echo off
rem Launch Lumen from the release folder, wherever it was unpacked.
cd /d "%~dp0"
"%~dp0gsgsim.exe" "%~dp0carts\lumen.dll" %*
