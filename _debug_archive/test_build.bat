@echo off
setlocal

set CC=E:\MinGW\MinGW\bin\gcc.exe
set CFLAGS=-I "e:\code\tank_game\SDL3-3.4.2\x86_64-w64-mingw32\include" -I "e:\code\tank_game\src" -c
set LDFLAGS=-L "e:\code\tank_game\SDL3-3.4.2\x86_64-w64-mingw32\lib" -lSDL3 -lOpenGL32 -lm

echo Compiling test...
%CC% %CFLAGS% -o obj\game.o     src\game.c
%CC% %CFLAGS% -o obj\obstacles.o src\obstacles.c
%CC% %CFLAGS% -o obj\enemy_ai.o  src\enemy_ai.c
%CC% %CFLAGS% -o obj\graphics.o  src\graphics.c
%CC% %CFLAGS% -o obj\menu3d.o    src\menu3d.c
%CC% %CFLAGS% -o obj\mini_gl.o   src\mini_gl.c
%CC% %CFLAGS% -o obj\test_render_main.o "c:\Users\11635\.trae-cn\work\6a68964e4a01fbb6bd600fe4\test_render_main.c"

if %errorlevel% neq 0 (
    echo Compile failed.
    exit /b %errorlevel%
)

echo Linking test...
%CC% obj\game.o obj\obstacles.o obj\enemy_ai.o obj\graphics.o obj\menu3d.o obj\mini_gl.o obj\test_render_main.o -o test_render.exe %LDFLAGS%

if %errorlevel% neq 0 (
    echo Link failed.
    exit /b %errorlevel%
)

echo Test build OK: test_render.exe
