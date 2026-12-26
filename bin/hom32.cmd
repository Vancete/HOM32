@echo off
rem HOM32's tools on Windows: `bin\hom32 ...` from PowerShell or cmd, the same as `py bin\hom32 ...` (bin/hom32).
setlocal
where py >nul 2>nul
if %errorlevel%==0 (py -3 "%~dp0hom32" %*) else (python "%~dp0hom32" %*)
exit /b %errorlevel%
