@echo off
setlocal
chcp 65001 >nul
set "PROJ=%~dp0"
if "%PROJ:~-1%"=="\" set "PROJ=%PROJ:~0,-1%"
cd /d "%PROJ%"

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

rem O compilador do ESP32 nao aceita espacos no caminho da pasta. Se houver,
rem a pasta e mapeada numa letra de unidade livre (subst) so durante a compilacao.
set "BUILD_DIR=%PROJ%"
set "SUBST_DRIVE="
if not "%PROJ%"=="%PROJ: =%" (
  for %%d in (X Y W V U T S R Q P O N M L K J I H) do (
    if not defined SUBST_DRIVE if not exist %%d:\ set "SUBST_DRIVE=%%d:"
  )
)
if defined SUBST_DRIVE (
  subst %SUBST_DRIVE% "%PROJ%"
  if errorlevel 1 (
    echo ERRO: nao consegui mapear a pasta numa letra de unidade.
    echo Mova o projeto para uma pasta sem espacos, por exemplo C:\xteink\cpr-vcodex
    pause
    exit /b 1
  )
  set "BUILD_DIR=%SUBST_DRIVE%\"
  echo Pasta com espacos: compilando a partir de %SUBST_DRIVE%
)

echo === Compilando firmware ===
cd /d "%BUILD_DIR%"
py -3.13 -X utf8 -m platformio run -e default
set "RESULT=%ERRORLEVEL%"
cd /d "%PROJ%"
if defined SUBST_DRIVE subst %SUBST_DRIVE% /d

if not "%RESULT%"=="0" (
  echo.
  echo ERRO na compilacao. Veja as mensagens acima.
  pause
  exit /b 1
)
set "FW=%PROJ%\.pio\build\default\firmware.bin"
echo.
echo Pronto! Arquivo gerado em:
echo %FW%
explorer /select,"%FW%"
pause
