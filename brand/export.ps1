$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
    & "$env:JAVA_HOME\bin\java.exe" "-Djava.awt.headless=true" --class-path "$env:ANDROID_HOME\cmdline-tools\latest\lib\lint-classpath.jar" Export.java
    if ($LASTEXITCODE) { throw "SVG conversion failed" }
    $argsList=@()
    $maps=@()
    $index=0
    foreach ($size in 256,128,64,48,32,24,16) {
        $argsList+=@('-i',"size-$size.png")
        $maps+=@('-map',"$index")
        ++$index
    }
    ffmpeg -y -v error @argsList @maps -c copy Sailframe.ico
    if ($LASTEXITCODE) { throw "ICO export failed" }
    Copy-Item -LiteralPath badge.xml,sail.xml -Destination ..\android\app\src\main\res\drawable
} finally { Pop-Location }
