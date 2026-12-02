@echo off
rem Перетащи один или несколько PNG на этот файл — он спросит, сколько цветов оставить.
chcp 65001 >nul
set /p N=Сколько цветов оставить? 
python "%~dp0reduce_colors.py" %* %N%
pause
