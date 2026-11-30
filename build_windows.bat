@echo off
rem Builds HitTrace on Windows (needs Visual Studio 2022+ with C++ and CMake).
cmake -B build -A x64 || exit /b 1
cmake --build build --config Release --parallel || exit /b 1
build\HitTraceTests_artefacts\Release\HitTraceTests.exe
echo.
echo VST3: build\HitTrace_artefacts\Release\VST3\HitTrace.vst3
echo Copy it to C:\Program Files\Common Files\VST3\ and rescan in Ableton.
