@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo === Atualizando codigo ===
git pull
echo === Compilando firmware ===
py -3.13 -X utf8 -m platformio run -e default
if errorlevel 1 (
  echo.
  echo ERRO na compilacao. Veja as mensagens acima.
  pause
  exit /b 1
)
set "FW=%~dp0.pio\build\default\firmware.bin"
echo.
echo Pronto! Arquivo gerado em:
echo %FW%
explorer /select,"%FW%"
pause
