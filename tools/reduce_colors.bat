@echo off
rem Перетащи один или несколько PNG на этот файл (не открывая его) — он спросит, сколько цветов оставить.
rem Результаты сохраняются в папку reduced_colors рядом с картинками.
chcp 65001 >nul
set /p N=Сколько цветов оставить? 
set SH=
set Q=n
set /p Q=Одна общая палитра для всех файлов (для кадров анимации)? [y/n] 
if /i "%Q%"=="y" set SH=--shared
python "%~dp0reduce_colors.py" %* %N% %SH%
pause
