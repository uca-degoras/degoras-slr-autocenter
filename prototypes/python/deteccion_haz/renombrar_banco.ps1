$src = "C:\Users\javio\Desktop\python\deteccion_haz"
$dst = "$src\banco_asicap"

Get-ChildItem $src -Directory -Filter "pruebas_*" | ForEach-Object {
    Get-ChildItem $_.FullName -Recurse -File -Filter *.png
} | ForEach-Object {
    $rel = $_.Directory.FullName.Substring($src.Length + 1)
    $out = Join-Path $dst $rel
    New-Item -ItemType Directory -Force -Path $out | Out-Null

    $n = $_.BaseName
    Copy-Item $_.FullName (Join-Path $out "2026-12-13-1200_0-Sint_$n.PNG")

    $txt = Join-Path $_.Directory.FullName "$n.txt"
    if (Test-Path $txt) {
        Copy-Item $txt (Join-Path $out "2026-12-13-1200_0-Sint_$n.PNG.txt")
    }
}
"Listo: $dst"