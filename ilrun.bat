@echo off
setlocal

set "PROJECT_DIR=%~dp0"
set "BUILD_DIR=%PROJECT_DIR%build"
set "APP_PATH=%BUILD_DIR%\IllusionLab3D.exe"

pushd "%PROJECT_DIR%" >nul
if errorlevel 1 (
    echo ERROR: Could not enter the project directory.
    exit /b 1
)

echo Closing existing IllusionLab 3D instances from this project...
powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; $app=[IO.Path]::GetFullPath($env:APP_PATH); $matches=Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'IllusionLab3D.exe' -and $_.ExecutablePath -and [IO.Path]::GetFullPath($_.ExecutablePath) -ieq $app }; foreach ($proc in $matches) { Stop-Process -Id $proc.ProcessId -Force -ErrorAction Stop }"
if errorlevel 1 (
    echo ERROR: Could not stop the existing project instance.
    popd
    exit /b 1
)

where.exe cmake >nul 2>nul
if errorlevel 1 (
    if not exist "%APP_PATH%" (
        echo ERROR: CMake is not on PATH and no existing application build was found.
        popd
        exit /b 1
    )
    echo CMake was not found; launching the existing build without rebuilding.
) else (
    echo Configuring the project...
    cmake -S "%PROJECT_DIR%" -B "%BUILD_DIR%"
    if errorlevel 1 (
        echo ERROR: CMake configuration failed.
        popd
        exit /b 1
    )

    echo Building IllusionLab3D...
    cmake --build "%BUILD_DIR%" --parallel
    if errorlevel 1 (
        echo ERROR: The project build failed.
        popd
        exit /b 1
    )
)

if not exist "%APP_PATH%" (
    echo ERROR: The application executable was not created.
    popd
    exit /b 1
)

echo Launching IllusionLab 3D...
"%APP_PATH%"
set "APP_EXIT_CODE=%ERRORLEVEL%"
popd
exit /b %APP_EXIT_CODE%
