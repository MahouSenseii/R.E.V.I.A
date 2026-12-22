param(
    [ValidateSet('Install', 'Compare', 'All', 'Use', 'Undo')]
    [string]$Mode = 'Install',
    [int]$Repeat = 1,
    [int]$ContextSize = 32768,
    [string]$Device = 'CUDA0',
    [int]$FitTargetMiB = 2048,
    [string]$Bench,
    [string]$Root,
    [string]$Store
)

# Tries Qwen4-35B-A3B as Main without disturbing what is installed.
#
#   Install   downloads a newer llama.cpp into its own folder and the model (36 GB).
#   Compare   runs the current Main model and Qwen4 one after the other, and prints how long
#             each takes to start answering, how fast it writes, and how many of the tasks in
#             ReviaAgentToolLive it gets right. Close Revia first: both need the GPU.
#   All       Install, then waits for Revia and Unreal to be closed, then Compare.
#   Use       points Main at Qwen4. Only five settings change.
#   Undo      puts those five settings back.
#
# The download goes to -Store, %LOCALAPPDATA%\Revia unless given: a repository kept in OneDrive
# would otherwise start uploading 36 GB. -Root is the Revia folder, if this script is not in it.
#
# The model has 35 billion weights and uses about 3 billion for each token, so most of it can
# stay in system memory. It needs about 32 GB free. The current llama.cpp cannot load it,
# which is why a second copy is installed beside the first instead of replacing it.

$ErrorActionPreference = 'Stop'
$repoRoot = if ($Root) { (Resolve-Path -LiteralPath $Root).ProviderPath } else { Split-Path -Parent $PSScriptRoot }
if (-not $Store) { $Store = Join-Path $env:LOCALAPPDATA 'Revia' }
. (Join-Path $PSScriptRoot 'ReviaAcceleration.ps1')

$version = 'b13604'
$serverFolder = Join-Path $Store "llama.cpp-$version"
$server = Join-Path $serverFolder 'llama-server.exe'
$models = Join-Path $Store 'Models'
$settingsPath = Join-Path $repoRoot 'Config/settings.json'
$trialFolder = Join-Path $repoRoot 'RuntimeData/Qwen4Trial'
$undoPath = Join-Path $trialFolder 'settings-before.json'

$release = "https://github.com/ggml-org/llama.cpp/releases/download/$version"
$packages = @(
    @{ Name = "llama-$version-bin-win-cuda-13.5-x64.zip"
       Sha  = 'ecafe7f65b38f072e49aa40532f163727fffd5a2a4e89ef3c6dc3935622420c8' }
    @{ Name = 'cudart-llama-bin-win-cuda-13.5-x64.zip'
       Sha  = 'c2bf4cc202bfbaaa7a0b75f5082457c3811326947bb216059b72839d844e9cba' }
)
$revision = '3260a77d6f04ad2a5b227b1915b6a1d148140fad'
$weights = "https://huggingface.co/unsloth/Qwen4-35B-A3B-GGUF/resolve/$revision/UD-Q4_K_XL"
$parts = @(
    @{ Name  = 'Qwen4-35B-A3B-UD-Q4_K_XL-00001-of-00002.gguf'
       Bytes = 24719106144
       Sha   = 'df7f699db92f4950ec820c89925eb40d912ea6a4c3f0388610b37ffe8a9421e6' }
    @{ Name  = 'Qwen4-35B-A3B-UD-Q4_K_XL-00002-of-00002.gguf'
       Bytes = 11520258240
       Sha   = '419b93856e79a6f2338160d98d3b6b75042c57786af92c3010405b7b808dc4b4' }
)
$changed = @('modelName', 'modelPath', 'serverExecutable', 'startupTimeoutSeconds', 'expertCache')

function Get-Settings { Get-Content -LiteralPath $settingsPath -Raw -Encoding UTF8 | ConvertFrom-Json }

function Resolve-FromRoot([string]$path) {
    if ([IO.Path]::IsPathRooted($path)) { return $path }
    return Join-Path $repoRoot $path
}

function Get-Busy {
    @(Get-Process -Name 'llama-server', 'UnrealEditor' -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name -Unique)
}

function Assert-Installed {
    if (-not (Test-Path -LiteralPath $server -PathType Leaf)) { throw 'Run this with -Mode Install first.' }
    foreach ($part in $parts) {
        $file = Join-Path $models $part.Name
        if (-not (Test-Path -LiteralPath $file -PathType Leaf) -or (Get-Item -LiteralPath $file).Length -ne $part.Bytes) {
            throw "$($part.Name) is missing or incomplete. Run this with -Mode Install."
        }
    }
}

function Install-Server {
    if (Test-Path -LiteralPath $server -PathType Leaf) {
        Write-Host "llama.cpp $version is already in $serverFolder."
        return
    }
    $extract = Join-Path $env:TEMP ('revia-qwen4-' + [Guid]::NewGuid().ToString('N'))
    try {
        New-Item -ItemType Directory -Path $extract -Force | Out-Null
        foreach ($package in $packages) {
            $archive = Join-Path $env:TEMP "revia-$($package.Name)"
            Get-ReviaVerifiedDownload -Uri "$release/$($package.Name)" -Destination $archive -Sha256 $package.Sha
            Expand-Archive -LiteralPath $archive -DestinationPath $extract -Force
        }
        $found = Get-ChildItem -LiteralPath $extract -Filter 'llama-server.exe' -File -Recurse | Select-Object -First 1
        if ($null -eq $found) { throw 'The verified llama.cpp package did not contain llama-server.exe.' }
        $target = Split-Path -Parent $server
        New-Item -ItemType Directory -Path $target -Force | Out-Null
        Get-ChildItem -LiteralPath $extract -Filter '*.dll' -File -Recurse | Copy-Item -Destination $target -Force
        # The server last, so a copy cut short is not mistaken for a finished install.
        Get-ChildItem -LiteralPath $found.Directory.FullName -File | Where-Object { $_.Name -ne 'llama-server.exe' } |
            Copy-Item -Destination $target -Force
        Copy-Item -LiteralPath $found.FullName -Destination $target -Force
    }
    finally {
        Remove-ReviaTempDirectory -Path $extract
    }
    Write-Host "llama.cpp $version is ready in $serverFolder. The one Revia uses now was not touched."
}

function Install-Weights {
    New-Item -ItemType Directory -Path $models -Force | Out-Null
    $missing = 0
    foreach ($part in $parts) {
        $file = Join-Path $models $part.Name
        if (-not (Test-Path -LiteralPath $file)) { $missing += $part.Bytes }
    }
    $free = [IO.DriveInfo]::new([IO.Path]::GetPathRoot($models)).AvailableFreeSpace
    if ($free -lt $missing + 5GB) {
        throw "The model needs $([math]::Round(($missing + 5GB) / 1GB)) GB of free disk space and there is $([math]::Round($free / 1GB)) GB."
    }
    foreach ($part in $parts) {
        $file = Join-Path $models $part.Name
        if (Test-Path -LiteralPath $file) {
            Write-Host "$($part.Name) is already here."
            continue
        }
        $partial = "$file.partial"
        Write-Host "Downloading $($part.Name) ($([math]::Round($part.Bytes / 1GB, 1)) GB). If it is interrupted, run this again and it carries on."
        if (-not (Test-Path -LiteralPath $partial) -or (Get-Item -LiteralPath $partial).Length -lt $part.Bytes) {
            & curl.exe --location --fail --retry 5 --continue-at - --output $partial "$weights/$($part.Name)"
            if ($LASTEXITCODE -ne 0) { throw "The download stopped (curl exit code $LASTEXITCODE)." }
        }
        Write-Host 'Checking the file. This takes a minute or two.'
        if ((Get-FileHash -LiteralPath $partial -Algorithm SHA256).Hash.ToLowerInvariant() -ne $part.Sha) {
            Remove-Item -LiteralPath $partial -Force
            throw "$($part.Name) did not match its published checksum and was deleted. Run this again."
        }
        Move-Item -LiteralPath $partial -Destination $file
    }
}

function Invoke-Chat([int]$port, [string]$key, [object[]]$messages, [int]$tokens) {
    $body = @{ messages = $messages; max_tokens = $tokens; temperature = 0.7; cache_prompt = $true
        chat_template_kwargs = @{ enable_thinking = $false } } | ConvertTo-Json -Depth 8
    return Invoke-RestMethod -Uri "http://127.0.0.1:$port/v1/chat/completions" -Method Post -ContentType 'application/json; charset=utf-8' `
        -Headers @{ Authorization = "Bearer $key" } -Body ([Text.Encoding]::UTF8.GetBytes($body)) -TimeoutSec 600
}

function Find-Bench {
    if ($Bench) { return (Resolve-Path -LiteralPath $Bench).ProviderPath }
    $found = Get-ChildItem -Path $repoRoot -Directory -Filter '*build*' |
        ForEach-Object { Get-ChildItem -LiteralPath $_.FullName -Filter 'ReviaAgentToolLive.exe' -File -Recurse -Depth 2 -ErrorAction SilentlyContinue } |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($found) { return $found.FullName }
    return $null
}

function Measure-Model([string]$label, [string]$executable, [string]$model, [string[]]$extra, [string]$benchPath) {
    $port = 8099
    $key = [Guid]::NewGuid().ToString('N')
    $log = Join-Path $trialFolder "$label.log"
    # Only what decides speed is set, and it is set as Revia sets it.
    $arguments = @('--model', "`"$model`"", '--host', '127.0.0.1', '--port', $port, '--api-key', $key, '--ctx-size', $ContextSize,
        '--parallel', 1, '--jinja', '--checkpoint-min-step', 512, '--device', $Device, '--split-mode', 'none', '--n-gpu-layers', 'auto',
        '--fit', 'on', '--fit-target', $FitTargetMiB, '--flash-attn', 'on', '--cache-type-k', 'q8_0', '--cache-type-v', 'q8_0',
        '--alias', 'agent-tool-live') + $extra
    Write-Host "`nLoading $label..."
    $process = Start-Process -FilePath $executable -ArgumentList $arguments -PassThru -WindowStyle Hidden -RedirectStandardError $log -RedirectStandardOutput "$log.out"
    try {
        $clock = [Diagnostics.Stopwatch]::StartNew()
        while ($true) {
            if ($process.HasExited) { throw "$label did not start. The reason is at the end of $log" }
            if ($clock.Elapsed.TotalSeconds -gt 600) { throw "$label did not finish loading in ten minutes. See $log" }
            try {
                if ((Invoke-RestMethod -Uri "http://127.0.0.1:$port/health" -TimeoutSec 5).status -eq 'ok') { break }
            }
            catch { }
            Start-Sleep -Seconds 2
        }
        $loaded = $clock.Elapsed.TotalSeconds

        # About as long as her own prompt: persona, tools and some conversation.
        $about = (1..95 | ForEach-Object { "Note $_`: the person mentioned a plan, a place and a time, and asked to be reminded about it later." }) -join "`n"
        $messages = @(@{ role = 'system'; content = "You are a friendly companion. What you know:`n$about" },
            @{ role = 'user'; content = 'Tell me about a quiet morning by the sea, in about 150 words.' })
        [void](Invoke-Chat $port $key @(@{ role = 'user'; content = 'Say hello.' }) 16)
        $first = Invoke-Chat $port $key $messages 300
        $messages += @{ role = 'assistant'; content = $first.choices[0].message.content }
        $messages += @{ role = 'user'; content = 'Now the same morning, but it is raining.' }
        $second = Invoke-Chat $port $key $messages 300
        $result = [ordered]@{
            model                  = $label
            loadSeconds            = [math]::Round($loaded, 1)
            newChatPromptTokens    = $first.timings.prompt_n
            newChatWaitSeconds     = [math]::Round($first.timings.prompt_ms / 1000, 2)
            nextMessageWaitSeconds = [math]::Round($second.timings.prompt_ms / 1000, 2)
            tokensPerSecond        = [math]::Round($second.timings.predicted_per_second, 1)
            tasksRight             = 'not run'
            secondsPerTask         = $null
        }
        if ($benchPath) {
            $env:REVIA_TRIAL_KEY = $key
            $out = Join-Path $trialFolder "$label-tasks.json"
            Push-Location $repoRoot
            try {
                & $benchPath --port $port --context $ContextSize --repeat $Repeat --key-env REVIA_TRIAL_KEY --out $out | Out-Host
                if ($LASTEXITCODE -eq 0) {
                    $tasks = Get-Content -LiteralPath $out -Raw | ConvertFrom-Json
                    $result.tasksRight = "$($tasks.passed) of $($tasks.ran)"
                    $result.secondsPerTask = [math]::Round($tasks.averageSeconds, 1)
                }
            }
            finally {
                Pop-Location
                Remove-Item Env:REVIA_TRIAL_KEY -ErrorAction SilentlyContinue
            }
        }
        return [pscustomobject]$result
    }
    finally {
        if (-not $process.HasExited) { $process.Kill(); [void]$process.WaitForExit(15000) }
    }
}

function Compare-Models {
    Assert-Installed
    New-Item -ItemType Directory -Path $trialFolder -Force | Out-Null
    $busy = Get-Busy
    if ($busy) { throw "$($busy -join ' and ') is running. Close it first, so both models get the same free GPU memory." }
    $benchPath = Find-Bench
    if (-not $benchPath) { Write-Warning 'ReviaAgentToolLive.exe was not found, so only speed is compared. Build that target to compare tasks too.' }
    $llm = (Get-Settings).llm
    $qwen4 = Join-Path $models $parts[0].Name
    $results = @()
    $current = Resolve-FromRoot $llm.modelPath
    if ([IO.Path]::GetFullPath($current) -ne [IO.Path]::GetFullPath($qwen4)) {
        $results += Measure-Model 'current' (Resolve-FromRoot $llm.serverExecutable) $current @('--load-mode', 'mmap') $benchPath
        # Saved as it goes, so a failure in the second model does not lose the first.
        Save-ReviaJsonFile -Path (Join-Path $trialFolder 'results.json') -Value $results
    }
    $results += Measure-Model 'qwen4' $server $qwen4 @('--moe-cache-fit') $benchPath
    Save-ReviaJsonFile -Path (Join-Path $trialFolder 'results.json') -Value $results
    $results | Format-List | Out-Host
    Write-Host 'The wait is the time before her first word. "New chat" reads everything; "next message" is the usual case.'
    Write-Host 'To switch, run this with -Mode Use. Results are in RuntimeData\Qwen4Trial.'
}

switch ($Mode) {
    'Install' {
        Install-Server
        Install-Weights
        Write-Host "`nReady. Close Revia and Unreal, then run this with -Mode Compare."
    }
    'Compare' { Compare-Models }
    'All' {
        New-Item -ItemType Directory -Path $trialFolder -Force | Out-Null
        Start-Transcript -LiteralPath (Join-Path $trialFolder 'run.log') -Force | Out-Null
        try {
            Install-Server
            Install-Weights
            while ($busy = Get-Busy) {
                Write-Host "Waiting for $($busy -join ' and ') to be closed. The comparison starts by itself after that."
                Start-Sleep -Seconds 30
            }
            Compare-Models
            Write-Host 'FINISHED'
        }
        catch {
            Write-Host "STOPPED: $_"
            throw
        }
        finally { Stop-Transcript | Out-Null }
    }
    'Use' {
        Assert-Installed
        $settings = Get-Settings
        if ($settings.llm.modelName -eq $parts[0].Name) {
            Write-Host 'Main already uses Qwen4.'
            return
        }
        $before = [ordered]@{}
        foreach ($name in $changed) {
            $property = $settings.llm.PSObject.Properties[$name]
            $before[$name] = if ($property) { $property.Value } else { $null }
        }
        New-Item -ItemType Directory -Path $trialFolder -Force | Out-Null
        Save-ReviaJsonFile -Path $undoPath -Value $before
        $after = @{ modelName = $parts[0].Name; modelPath = (Join-Path $models $parts[0].Name).Replace('\', '/')
            serverExecutable = $server.Replace('\', '/'); startupTimeoutSeconds = 300; expertCache = $true }
        foreach ($name in $changed) { $settings.llm | Add-Member -NotePropertyName $name -NotePropertyValue $after[$name] -Force }
        Save-ReviaJsonFile -Path $settingsPath -Value $settings -Depth 32
        Write-Host 'Main will use Qwen4 when Revia next starts. To go back, run this with -Mode Undo.'
        if ($settings.llm.visionEnabled) {
            Write-Warning "Main's own vision is on and its projector belongs to the old model. Turn llm.visionEnabled off, or she will not start."
        }
    }
    'Undo' {
        if (-not (Test-Path -LiteralPath $undoPath -PathType Leaf)) { throw 'There is nothing to undo.' }
        $before = Get-Content -LiteralPath $undoPath -Raw | ConvertFrom-Json
        $settings = Get-Settings
        foreach ($name in $changed) {
            if ($null -eq $before.$name) { $settings.llm.PSObject.Properties.Remove($name) }
            else { $settings.llm | Add-Member -NotePropertyName $name -NotePropertyValue $before.$name -Force }
        }
        Save-ReviaJsonFile -Path $settingsPath -Value $settings -Depth 32
        Remove-Item -LiteralPath $undoPath
        Write-Host "Main uses $($settings.llm.modelName) again. The downloaded files were left in place."
    }
}
