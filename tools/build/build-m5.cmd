@echo off
setlocal
call "%~dp0..\..\build.cmd" "%~1" screen
exit /b %errorlevel%
