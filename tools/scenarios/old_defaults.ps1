# The keys whose code default changed on 2026-11-29 (owner: the 3C ownership stack on by default; OwnNear on 2026-11-30), with the default
# that every scenario run before then had. A feature scenario passes its -Set through Add-OldDefaults, so a key it does
# not set keeps the value its recorded runs had. S-boot and S-link on their own test the template as it ships.
$OldDefaults = [ordered]@{
  'Coop.Avatar' = '1'; 'Coop.Guards' = '0'; 'Coop.GuardKeyBind' = '0'; 'Coop.ReplicaSpawn' = '0'
  'Coop.OwnCombat' = '0'; 'Coop.OwnConflict' = '0'; 'Coop.ReplicaAliasKeep' = '0'; 'Coop.ReplicaHold' = '0'; 'Coop.OwnRebody' = '0'; 'Coop.OwnNear' = '0'; 'Coop.ReplicaBlind' = '0'
}
function Add-OldDefaults([string[]]$Set) {
  $have = @{}; foreach ($kv in $Set) { $have[($kv -split '=', 2)[0].ToLower()] = $true }
  [string[]](@($Set) + @($OldDefaults.Keys | Where-Object { -not $have[$_.ToLower()] } | ForEach-Object { "$_=$($OldDefaults[$_])" }))
}
