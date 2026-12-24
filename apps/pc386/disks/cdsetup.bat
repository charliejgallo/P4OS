@echo off
cls
echo This floppy copies the WIN95 folder of the CD to the hard disk C: and
echo starts the installer from there. It is for a CD that does not boot.
echo.
if not exist C:\NUL goto nodisk
choice /C:YN Start now
if errorlevel 2 goto end
cdcopy win95
if errorlevel 1 goto end
C:
cd \WIN95
setup
goto end
:nodisk
echo There is no hard disk, or it has no format: create one in the app's menu.
:end
