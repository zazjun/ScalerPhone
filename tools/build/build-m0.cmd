@echo off
setlocal
call "%~dp0..\..\build.cmd" "%~1" m0
exit /b %errorlevel%
