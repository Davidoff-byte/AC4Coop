# The keys whose code default changed on 2026-11-29 (owner: the 3C ownership stack on by default; OwnNear on 2026-11-30), with the default
# that every scenario run before then had. A feature scenario passes its -Set through Add-OldDefaults, so a key it does
# not set keeps the value its recorded runs had. S-boot and S-link on their own test the template as it ships.
$OldDefaults = [ordered]@{
  'Coop.Avatar' = '1'; 'Coop.Guards' = '0'; 'Coop.GuardKeyBind' = '0'; 'Coop.ReplicaSpawn' = '0'
  'Coop.OwnCombat' = '0'; 'Coop.OwnConflict' = '0'; 'Coop.ReplicaAliasKeep' = '0'; 'Coop.ReplicaHold' = '0'; 'Coop.OwnRebody' = '0'; 'Coop.OwnNear' = '0'; 'Coop.ReplicaBlind' = '0'
}
# 2026-12-05 (the owner's call after S-sea-defaults runs 7-8): the sea and world flags went to 1 / 15000; every scenario recorded before
# then ran them at 0. Add-OldDefaults pins them too; sea scenarios that keep today's on-foot defaults use Add-PreSeaDefaults.
# 2026-12-05, later (the owner's call, "whatever is best"): PropCacheGuard went to 1; runs recorded before then had it at 0 unless they set it.
$SeaOldDefaults = [ordered]@{
  'Coop.ShipReplaySettleMs' = '0'; 'Coop.PeerShip' = '0'; 'Coop.WorldWeather' = '0'; 'Coop.Naval' = '0'; 'Coop.Boarding' = '0'; 'Coop.NavNullGuard' = '0'; 'Coop.WorldTime' = '0'; 'Coop.GhostNeutral' = '0'
  'Coop.PropCacheGuard' = '0'
}
function Add-PreSeaDefaults([string[]]$Set) {
  $have = @{}; foreach ($kv in $Set) { $have[($kv -split '=', 2)[0].ToLower()] = $true }
  [string[]](@($Set) + @($SeaOldDefaults.Keys | Where-Object { -not $have[$_.ToLower()] } | ForEach-Object { "$_=$($SeaOldDefaults[$_])" }))
}
function Add-OldDefaults([string[]]$Set) {
  $have = @{}; foreach ($kv in $Set) { $have[($kv -split '=', 2)[0].ToLower()] = $true }
  Add-PreSeaDefaults ([string[]](@($Set) + @($OldDefaults.Keys | Where-Object { -not $have[$_.ToLower()] } | ForEach-Object { "$_=$($OldDefaults[$_])" })))
}
