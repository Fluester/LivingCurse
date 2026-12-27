Get-Process -Name "DarkSoulsIII" -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
