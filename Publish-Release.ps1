[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidatePattern('\Av[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}\z')]
    [string] $Tag
)

$ErrorActionPreference = 'Stop'
$repository = '3roman/explorerplus'

function Invoke-Git {
    git @args
    if ($LASTEXITCODE -ne 0) { throw "Git failed (exit code $LASTEXITCODE)." }
}

Push-Location -LiteralPath $PSScriptRoot
try {
    $pushUrls = @(Invoke-Git remote get-url --push --all origin)
    $expected = [regex]::Escape($repository)
    if ($pushUrls.Count -ne 1 -or $pushUrls[0] -notmatch "\A(?:https://github\.com/|git@github\.com:)$expected(?:\.git)?/?\z") {
        throw "Set origin's push URL to GitHub repository $repository."
    }

    $branch = Invoke-Git symbolic-ref --quiet --short HEAD
    if (Invoke-Git status --porcelain) {
        throw 'Commit your changes before publishing.'
    }

    if (($Tag.Substring(1).Split('.') | Where-Object { [int] $_ -gt 65535 })) {
        throw 'Version components must fit in 16 bits.'
    }

    Invoke-Git cat-file -e 'HEAD:.github/workflows/release.yml'
    Invoke-Git cat-file -e 'HEAD:LICENSE'
    $head = Invoke-Git rev-parse HEAD
    $ref = "refs/tags/$Tag"
    $existing = git rev-parse --verify --quiet "${ref}^{commit}"
    if ($LASTEXITCODE -eq 0) {
        if ($existing -ne $head) { throw "Tag $Tag already points at a different commit." }
    }
    elseif ($LASTEXITCODE -eq 1) {
        Invoke-Git tag -- $Tag
    }
    else {
        throw "Unable to check tag $Tag."
    }

    Invoke-Git push origin "HEAD:refs/heads/$branch"
    Invoke-Git push origin "${ref}:${ref}"
    Write-Host "GitHub Actions: https://github.com/$repository/actions"
}
finally {
    Pop-Location
}
