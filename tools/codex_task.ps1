# Passa uma tarefa ao Codex CLI (codex exec) e grava o log e a resposta final.
# Uso: tools/codex_task.ps1 -Nome ragdoll -Brief caminho\brief.md
# O Lead (Claude) escreve o Contrato de Engenharia no brief; o Codex segue o AGENTS.md e não faz commit.
param(
    [Parameter(Mandatory)] [string]$Nome,
    [Parameter(Mandatory)] [string]$Brief,
    [string]$Notas = "$env:LOCALAPPDATA\Claude-Data\claude_pzs8sxrjxfjjc\side-session-notes\local_293e9023-9491-44d7-8b78-31d9fb964f9a",
    [switch]$Continuar
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$pkg = Get-AppxPackage OpenAI.Codex | Sort-Object Version -Descending | Select-Object -First 1
$cx = if ($pkg) { Join-Path $pkg.InstallLocation "app\resources\codex.exe" }
if (-not $cx -or -not (Test-Path $cx)) { throw "codex.exe nao encontrado (app OpenAI Codex instalado?)" }
$dir = Join-Path $Notas "codex"
New-Item -ItemType Directory -Force $dir | Out-Null
$log = Join-Path $dir "$Nome.log"
$out = Join-Path $dir "$Nome.resposta.md"
$prompt = Get-Content -Raw -Encoding utf8 $Brief
$roots = "['" + ($Notas -replace '\\', '/') + "']" # (aspas simples: o PowerShell 5.1 come as duplas ao chamar um .exe)
$cargs = @('exec', '-C', $repo, '-s', 'workspace-write', '-c', "sandbox_workspace_write.writable_roots=$roots", '-o', $out)
if ($Continuar) { $cargs = @('exec', 'resume', '--last', '-o', $out) }
"[$(Get-Date -Format s)] codex $Nome comecou" | Out-File -Append -Encoding utf8 $log
$ErrorActionPreference = 'Continue' # (no 5.1, o stderr de um .exe com 'Stop' vira erro e mata o script)
$OutputEncoding = [Console]::OutputEncoding = [Text.UTF8Encoding]::new($false) # (o pipe para o .exe ia em ASCII: acentos viravam ?)
$pin = Join-Path $dir "$Nome.prompt.md"
[IO.File]::WriteAllText($pin, $prompt, [Text.UTF8Encoding]::new($false))
# (Start-Process: os bytes vão direto, em UTF-8; o *>> do 5.1 gravava UTF-16. O progresso do codex sai no stderr = o log)
$q = (($cargs + '-') | ForEach-Object { if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ } }) -join ' '
$err = "$log.part"
$p = Start-Process -FilePath $cx -ArgumentList $q -RedirectStandardInput $pin -RedirectStandardOutput "$log.stdout" `
     -RedirectStandardError $err -NoNewWindow -PassThru
while (-not $p.HasExited) { Start-Sleep -Seconds 2; if (Test-Path $err) { Copy-Item $err "$log.live" -Force -ErrorAction SilentlyContinue } }
$p.WaitForExit(); $LASTEXITCODE = $p.ExitCode
if (Test-Path $err) { Get-Content -Raw -Encoding utf8 $err | Out-File -Append -Encoding utf8 $log; Remove-Item $err, "$log.live" -ErrorAction SilentlyContinue }
"[$(Get-Date -Format s)] codex $Nome terminou, codigo $LASTEXITCODE" | Out-File -Append -Encoding utf8 $log
exit $LASTEXITCODE
