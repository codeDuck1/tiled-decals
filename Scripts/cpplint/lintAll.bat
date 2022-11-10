@echo off
if exist "%~dp0/../../Common_3/OS" (call lint.bat "%~dp0/../../Common_3/OS")
if exist "%~dp0/../../Common_3/Renderer" (call lint.bat "%~dp0/../../Common_3/Renderer")
if exist "%~dp0/../Examples_3/" (call lint.bat "%~dp0/../Examples_3/")
