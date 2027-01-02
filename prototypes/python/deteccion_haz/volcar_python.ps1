$script = "S:\workspace\prototypes\python\deteccion_haz"
$datos  = "C:\Users\javio\Desktop\python\deteccion_haz"
$out    = "$datos\csv_py"

Set-Location $script
New-Item -ItemType Directory -Force -Path $out | Out-Null

$carpetas = Get-ChildItem $datos -Directory -Filter "pruebas_*" |
    ForEach-Object { Get-ChildItem $_.FullName -Recurse -File -Filter *.png } |
    ForEach-Object { $_.Directory.FullName } |
    Sort-Object -Unique

"Series encontradas: $($carpetas.Count)"

foreach ($d in $carpetas) {
    $rel = $d.Substring($datos.Length + 1)
    $nombre = $rel -replace '[\\/]', '_'
    $cam = if ($rel -match '\\rasa\\') { "RASA" } else { "585MC" }
    Write-Host ">> $rel"
    python "$script\exportar_python.py" $d $cam "$out\$nombre.csv"
}