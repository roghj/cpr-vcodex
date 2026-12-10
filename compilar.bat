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
rem a pasta-mae e mapeada numa letra de unidade livre (subst) so durante a
rem compilacao, e o projeto e compilado em X:\<nome da pasta>. Nao pode ser a
rem raiz da unidade: o CMake usa o nome da pasta como nome do projeto.
for %%p in ("%PROJ%\..") do set "PARENT=%%~fp"
for %%n in ("%PROJ%") do set "PROJ_NAME=%%~nxn"
set "BUILD_DIR=%PROJ%"
set "SUBST_DRIVE="
if not "%PROJ%"=="%PROJ: =%" (
  for %%d in (X Y W V U T S R Q P O N M L K J I H) do (
    if not defined SUBST_DRIVE if not exist %%d:\ set "SUBST_DRIVE=%%d:"
  )
)
if defined SUBST_DRIVE (
  subst %SUBST_DRIVE% "%PARENT%"
  if errorlevel 1 (
    echo ERRO: nao consegui mapear a pasta numa letra de unidade.
    echo Renomeie a pasta do projeto para um caminho sem espacos.
    pause
    exit /b 1
  )
  set "BUILD_DIR=%SUBST_DRIVE%\%PROJ_NAME%"
  echo Pasta com espacos: compilando a partir de %SUBST_DRIVE%\%PROJ_NAME%
)

rem Uma tentativa antiga, compilada da raiz de uma unidade, deixou um
rem CMakeLists.txt sem nome de projeto ("project()"). O PlatformIO so cria
rem esses arquivos quando faltam, entao apaga os gerados com defeito.
if exist "%PROJ%\CMakeLists.txt" (
  findstr /c:"project()" "%PROJ%\CMakeLists.txt" >nul 2>nul
  if not errorlevel 1 (
    echo Removendo CMakeLists.txt gerado com defeito...
    del "%PROJ%\CMakeLists.txt"
    if exist "%PROJ%\src\CMakeLists.txt" (
      findstr /c:"automatically generated" "%PROJ%\src\CMakeLists.txt" >nul 2>nul
      if not errorlevel 1 del "%PROJ%\src\CMakeLists.txt"
    )
    if exist "%PROJ%\.pio\build\default" rmdir /s /q "%PROJ%\.pio\build\default"
  )
)

rem Mesma versao do PlatformIO que o CI usa (pioarduino 6.1.19). A 6.2.0
rem pede outro SCons que o da plataforma ESP32, e os dois se reinstalam um
rem sobre o outro no meio da compilacao ("No module named
rem 'SCons.Tool.FortranCommon'"). Ver pioarduino/platform-espressif32#529.
echo === Conferindo versao do PlatformIO ===
py -3.13 -m pip install -q --disable-pip-version-check -U "https://github.com/pioarduino/platformio-core/archive/refs/tags/v6.1.19.zip"
set "PENV_PY=%USERPROFILE%\.platformio\penv\Scripts\python.exe"
if exist "%PENV_PY%" (
  py -3.13 -m pip --python "%PENV_PY%" install -q --disable-pip-version-check "pioarduino==6.1.19"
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
