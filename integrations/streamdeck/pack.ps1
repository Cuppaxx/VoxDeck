# Builds integrations\streamdeck\dist\com.cuppax.voxdeck.streamDeckPlugin (needs Node.js; nothing else).
# Double-click the resulting file to install it into the Stream Deck app.
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try { node pack.js } finally { Pop-Location }
