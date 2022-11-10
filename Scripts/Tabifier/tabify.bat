@echo off
:: Call from root of the forge with no extra arguments
:: Call from Scripts folder without extra Arguments
:: Call from anywhere with the root of the forge as the argument 
set excludes=/exclude:"*\ThirdParty\*.*;*\Jenkins\*.*;*\Documents\*.*;*\Scripts\*.*;*\Tools\*.*;*\Xbox\*.*;*\.git\*.*;*\PixelPuzzle\*.*;*\Aura\*.*"
set extensions=/ext:"c;cc;cpp;cs;cxx;h;hpp;hxx;m;mm"
set additionalParams=/cstyle /usetabs

if "%1"=="" (
set directory="%~dp0..\..\"
) else (
set directory=%1 
)

pushd %directory%
.\Scripts\Tabifier\tabspace.exe %additionalParams% %extensions% %excludes% 2>&1
popd
