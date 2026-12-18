@echo off
setlocal
windres src/resource.rc -O coff -o resource.o || exit /b 1
g++ -std=c++17 -O3 -s -static -mwindows -Wall -Wextra -Wno-unused-variable -Wno-missing-field-initializers -Wno-cast-function-type src/main.cpp resource.o -ld2d1 -ldwrite -ldwmapi -lole32 -lgdi32 -luser32 -lshell32 -lwinhttp -lcomdlg32 -ladvapi32 -lcrypt32 -lws2_32 -o DeskCalNative.exe || exit /b 1
echo Build succeeded: DeskCalNative.exe
