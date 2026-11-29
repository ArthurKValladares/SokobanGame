@echo off
setlocal
rem Builds the dev preset inside the Visual Studio environment, then launches
rem the game four times to compare a launch that scans the glTF documents
rem with launches that reuse the kept texture catalog.
cd /d "%~dp0.."

call "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
where cl >nul 2>nul
if errorlevel 1 goto :noenvironment
where ninja >nul 2>nul
if errorlevel 1 goto :noenvironment

cmake --preset dev
if errorlevel 1 goto :failed
cmake --build --preset dev
if errorlevel 1 goto :failed

set "EXE=out\dev\Debug\sokoban.exe"
set "SAVE=out\catalog-check"
set "CACHE=%SAVE%\texture_catalog_cache.bin"

echo.
echo Launch 0: warm-up after the build, not measured
"%EXE%" --smoke-frames 2 --save-directory "%SAVE%" >nul 2>nul
echo   exit code %ERRORLEVEL%

if exist "%CACHE%" del /q "%CACHE%"
echo Launch 1: no kept catalog, scans every document
"%EXE%" --smoke-frames 2 --save-directory "%SAVE%" >nul 2>nul
echo   exit code %ERRORLEVEL%

echo Launch 2: kept catalog
"%EXE%" --smoke-frames 2 --save-directory "%SAVE%" >nul 2>nul
echo   exit code %ERRORLEVEL%

echo Launch 3: kept catalog
"%EXE%" --smoke-frames 2 --save-directory "%SAVE%" >nul 2>nul
echo   exit code %ERRORLEVEL%

echo.
echo Done. The log is %SAVE%\log.txt
exit /b 0

:noenvironment
echo The Visual Studio build environment did not load: cl or ninja is missing.
echo Nothing was configured or built.
exit /b 1

:failed
echo The build failed. No launch was made.
exit /b 1
