@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist build-er-tft0509\host-tests mkdir build-er-tft0509\host-tests
cl /nologo /std:c++17 /EHsc /I main tools/er_tft0509_tests/main.cpp /Fo:build-er-tft0509/host-tests/ /Fe:build-er-tft0509/host-tests/er_tft0509_tests.exe
if errorlevel 1 exit /b 1
build-er-tft0509\host-tests\er_tft0509_tests.exe
