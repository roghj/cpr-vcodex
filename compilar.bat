@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo === Atualizando codigo ===
where git >nul 2>nul
if errorlevel 1 (
  echo AVISO: o comando git nao foi encontrado. Atualize pelo GitHub Desktop
  echo ^(Fetch origin e Pull origin^) antes de compilar.
) else (
  git pull
  if errorlevel 1 echo AVISO: git pull falhou. Atualize pelo GitHub Desktop antes de compilar.
)
for /f %%h in ('git rev-parse --short HEAD 2^>nul') do echo Versao do codigo: %%h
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
