function Get-VerifiedPackage {
    param(
        [string] $Directory,
        [string] $Name,
        [string] $Purpose,
        [string] $Url,
        [string] $Sha512,
        [switch] $Offline
    )

    $file = Join-Path $Directory $Name
    $partial = "$file.partial"
    if ((Test-Path -LiteralPath $file) -and (Get-FileHash -LiteralPath $file -Algorithm SHA512).Hash -eq $Sha512) {
        Write-Host "Cached and verified: $Name ($Purpose)"
        return $file
    }
    if ((Test-Path -LiteralPath $partial) -and (Get-FileHash -LiteralPath $partial -Algorithm SHA512).Hash -eq $Sha512) {
        [IO.File]::Move($partial, $file, $true)
        Write-Host "Recovered verified download: $Name ($Purpose)"
        return $file
    }
    if ($Offline) {
        throw "Offline: missing a complete verified copy of $Name ($Purpose) in $Directory."
    }

    $curl = (Get-Command curl.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
    for ($attempt = 1; $attempt -le 6; $attempt++) {
        $offset = if (Test-Path -LiteralPath $partial) { (Get-Item -LiteralPath $partial).Length } else { 0 }
        Write-Host "Downloading $Name ($Purpose), attempt $attempt/6, offset $offset bytes."
        $arguments = @('--fail', '--location', '--connect-timeout', '20', '--speed-limit', '1024',
            '--speed-time', '45', '--output', $partial, '--write-out', '%{http_code}')
        if ($offset -gt 0) {
            $arguments += @('--continue-at', '-')
        }
        # curl возвращает ошибку при обрыве. Следующая попытка берёт фактический размер файла.
        $PSNativeCommandUseErrorActionPreference = $false
        $httpStatus = & $curl @arguments $Url
        $exitCode = $LASTEXITCODE
        if ((Test-Path -LiteralPath $partial) -and (Get-FileHash -LiteralPath $partial -Algorithm SHA512).Hash -eq $Sha512) {
            [IO.File]::Move($partial, $file, $true)
            Write-Host "Downloaded and verified: $Name"
            return $file
        }
        if ($exitCode -eq 0 -and $offset -eq 0) {
            # Полная передача с неверной суммой не должна стать основой следующей докачки.
            if (Test-Path -LiteralPath $partial) {
                Remove-Item -LiteralPath $partial
            }
            throw "SHA-512 mismatch after a complete download of $Name."
        }
        if ($offset -gt 0 -and ($exitCode -in 0, 33, 36 -or $httpStatus -eq '416')) {
            Write-Host "The partial download cannot be resumed; restarting $Name."
            Remove-Item -LiteralPath $partial
        } elseif ($attempt -lt 6) {
            Start-Sleep -Seconds ([Math]::Min(8, $attempt * 2))
        }
    }
    throw "Download failed for $Name (curl $exitCode, HTTP $httpStatus). Any partial download is retained for the next run."
}
