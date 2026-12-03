@echo off
rem Build the static AArch64 update-binary helpers for HMD860 root kit.
rem Requires LLVM clang + lld in PATH.
set KIT=D:\ZYT\Documents\deepseek-harness\default-workspace\work\hmd860-root-kit
set CFLAGS=--target=aarch64-linux-gnu -ffreestanding -nostdlib -static -O2 -fno-builtin -fno-stack-protector -fno-asynchronous-unwind-tables -march=armv8-a -fuse-ld=lld -Wl,-e,_start -Wl,--build-id=none
cd /d "%KIT%\src"
if not exist "%KIT%\prebuilt" mkdir "%KIT%\prebuilt"
clang %CFLAGS% -o "%KIT%\prebuilt\update-binary-dump" helper_dump.c
echo dump EXITCODE=%ERRORLEVEL%
clang %CFLAGS% -o "%KIT%\prebuilt\update-binary-flash" helper_flash.c
echo flash EXITCODE=%ERRORLEVEL%
