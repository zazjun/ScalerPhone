@echo off
setlocal
call "%~dp0..\..\build.cmd" "%~1" ae
exit /b %errorlevel%
