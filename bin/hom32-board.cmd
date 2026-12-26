@echo off
rem The board over USB on Windows: `bin\hom32-board ...` from PowerShell or cmd, the same as `py bin\hom32-board ...`.
setlocal
where py >nul 2>nul
if %errorlevel%==0 (py -3 "%~dp0hom32-board" %*) else (python "%~dp0hom32-board" %*)
exit /b %errorlevel%
