@echo off
setlocal
cd /d "%~dp0"

set CC=C:\mingw64\bin\gcc.exe
set SDL=SDL3-3.4.2\x86_64-w64-mingw32
set CFLAGS=-I "%SDL%\include" -I "src\imgui" -I "src\imgui\backends" -DDEBUG -c
set CXXFLAGS=-I "%SDL%\include" -I "src\imgui" -I "src\imgui\backends" -DDEBUG -std=c++17 -c
set LDFLAGS=-L "%SDL%\lib" -lSDL3 -lOpenGL32 -lm -lstdc++

echo Compiling...
%CC% %CXXFLAGS% -o obj\main.o     src\main.cpp
%CC% %CFLAGS%  -o obj\game.o     src\game.c
%CC% %CFLAGS%  -o obj\obstacles.o src\obstacles.c
%CC% %CFLAGS%  -o obj\enemy_ai.o  src\enemy_ai.c
%CC% %CFLAGS%  -o obj\graphics.o  src\graphics.c
%CC% %CFLAGS%  -o obj\menu3d.o    src\menu3d.c
%CC% %CFLAGS%  -o obj\mini_gl.o   src\mini_gl.c
%CC% %CFLAGS%  -o obj\cJSON.o     src\cJSON.c
%CC% %CFLAGS%  -o obj\config.o    src\config.c
%CC% %CFLAGS%  -o obj\profile.o  src\profile.c
%CC% %CFLAGS%  -o obj\inventory.o  src\inventory.c
%CC% %CXXFLAGS% -o obj\enemy_behavior.o src\enemy_behavior.cpp

echo Compiling ImGui...
%CC% %CXXFLAGS% -o obj\imgui.o             src\imgui\imgui.cpp
%CC% %CXXFLAGS% -o obj\imgui_demo.o        src\imgui\imgui_demo.cpp
%CC% %CXXFLAGS% -o obj\imgui_draw.o        src\imgui\imgui_draw.cpp
%CC% %CXXFLAGS% -o obj\imgui_tables.o      src\imgui\imgui_tables.cpp
%CC% %CXXFLAGS% -o obj\imgui_widgets.o     src\imgui\imgui_widgets.cpp
%CC% %CXXFLAGS% -o obj\imgui_impl_sdl3.o   src\imgui\backends\imgui_impl_sdl3.cpp
%CC% %CXXFLAGS% -o obj\imgui_impl_sdlrenderer3.o src\imgui\backends\imgui_impl_sdlrenderer3.cpp

if %errorlevel% neq 0 (
    echo Compile failed.
    exit /b %errorlevel%
)

echo Linking...
%CC% obj\*.o -o tank_game.exe %LDFLAGS%

if %errorlevel% neq 0 (
    echo Link failed.
    exit /b %errorlevel%
)

echo Build OK: tank_game.exe
