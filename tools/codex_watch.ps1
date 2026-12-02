# Acompanha ao vivo o que o Codex está fazendo numa tarefa (o log do tools/codex_task.ps1).
# Uso: tools/codex_watch.ps1 -Nome ragdoll
param(
    [string]$Nome = 'ragdoll',
    [string]$Notas = "$env:LOCALAPPDATA\Claude-Data\claude_pzs8sxrjxfjjc\side-session-notes\local_293e9023-9491-44d7-8b78-31d9fb964f9a"
)
$log = Join-Path $Notas "codex\$Nome.log"
# (durante a tarefa o progresso fica em <nome>.log.part, que o codex_task.ps1 junta ao .log no fim)
if (Test-Path "$log.part") { $log = "$log.part" }
if (-not (Test-Path $log)) { Write-Host "Sem log ainda: $log"; exit 1 }
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
# (o log antigo pode ter trechos em UTF-16 do *>>: lê os bytes e tira os zeros entre as letras)
$pos = 0
Write-Host "Codex '$Nome' - acompanhando $log (Ctrl+C sai)" -ForegroundColor Cyan
while ($true) {
    if (-not (Test-Path $log)) { Write-Host "`n[a tarefa terminou: resposta em $(Join-Path $Notas "codex\$Nome.resposta.md")]" -ForegroundColor Cyan; break }
    $fs = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite')
    try {
        if ($fs.Length -gt $pos) {
            $fs.Seek($pos, 'Begin') | Out-Null
            $buf = New-Object byte[] ($fs.Length - $pos)
            $n = $fs.Read($buf, 0, $buf.Length); $pos += $n
            $clean = [byte[]]($buf[0..($n - 1)] | Where-Object { $_ -ne 0 -and $_ -ne 0xFF -and $_ -ne 0xFE })
            if ($clean.Length) { Write-Host -NoNewline ([Text.Encoding]::UTF8.GetString($clean)) }
        }
    } finally { $fs.Close() }
    Start-Sleep -Milliseconds 700
}
