@echo off
rem Drop the GOG installer (or the folder of the installed game) on this file. See remaster.py.
setlocal
set PY=python
where py >nul 2>nul && set PY=py -3
%PY% "%~dp0remaster.py" %*
pause
