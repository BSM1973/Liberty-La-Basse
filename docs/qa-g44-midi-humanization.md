# G4.4 — Advanced MIDI Humanization Engine

G4.3 est vert (50621955694), sur macOS ARM64, Windows x64 et
concordance. G4.1 reste en attente de qualification DI indépendante.
Aucun changement des détecteurs, du DSP, des rapports acoustiques, de
MAIN, de G3.26 ou des tests SUB-10. L'humanisation concerne exclusivement
le fichier MIDI exporté par le kit expérimental hors ligne, pas le
routage temps réel ou l'interface du plugin.

## Paramètres

Créer une configuration explicite, désactivée par défaut :
```sh
python tests/di_midi_humanization.py --init-humanization humanisation.json
```

Exemple à modifier manuellement :
```json
{
  "schema": 1,
  "seed": 141,
  "timing_ms": 5,
  "velocity_jitter": 4,
  "beat_accents": [4, 0, 2, 0],
  "accent_window_ms": 20
}
```

- timing_ms : 0 à 10 ms max absolu, arrondi vers le bas dans
  l'espace des ticks MIDI ; 0 préserve le timing.
- velocity_jitter : 0 à 12 unités MIDI.
- beat_accents : tableau vide ou 1 à 16 valeurs de -12 à +12, appliquées
  près du temps entier au tempo explicite du profil. Ce sont des accents
  répétitifs définis par l'utilisateur, pas une détection de métrique.
- accent_window_ms : 0 à 50 ms de tolérance autour du temps.
- seed : entier non signé 32 bits ; mêmes données/préférences = même
  rendu, via SHA256 déterministe par origine, domaine et seed.

La vélocité résultante reste entre 1 et 127, et la modification totale
par rapport au MIDI avant humanisation est bornée à ±24. Les durées
des notes, hauteurs, canaux et ordre musical sont préservés. Les décalages
respectent les limites de fichier et les intervalles disponibles : les
notes avec peu d'espace peuvent être bloquées au décalage 0. Le moteur
ne crée aucune note, ne recalcule pas les positions acoustiques et ne
déplace pas les ghost notes/percussions. Une note ambiguë, une note
liée à une preuve acoustique positive (même supprimée lors de la fusion),
un voisin de gap, un override manuel ou un pitch bend manuel est
protégé en temps ET en vélocité. Les commandes de keyswitch normal
restent attachées à leur note déplacée ; les autres restent intactes.
Une analyse de fusion manquante ou incomplète bloque l'humanisation
active. Aucun seuil de reconnaissance n'est retouché.

## Export local

```sh
python tests/di_midi_humanization.py --native-report analyse.json --profile mon-profil.json --humanization humanisation.json --midi sortie.mid --audit audit.json
```

Ajouter --experimental-articulations uniquement si le profil G4.3
transmet des articulations ; --overrides corrections.json si souhaité.
Les deux opt-ins restent indépendants. L'audit contient les empreintes
du MIDI initial, du MIDI transformé et de la configuration, les
décalages réellement appliqués, les vélocités et les motifs de
protection. Une configuration inactive rend des octets MIDI identiques
au G4.3. Les sources et les rapports précédents ne sont pas écrasés.

## Validation

Tests de logique : reproductibilité, seed différent, limites temporelles
et vélocités, accents, durée et ordre, notes contiguës, réservation des
notes ambiguës, protection de la fusion, des overrides et des bends,
refus de collisions et des données incomplètes, identité du mode
désactivé. Le bridge CI analyse des signaux générés de notes ordinaires
et de vibrato et archive les fichiers MIDI et l'audit sur les deux OS.
Les tests G4.2 et G4.3 restent exécutés.

Cette étape ne mesure pas la latence humaine. Le maximum de décalage
musical volontaire de 10 ms n'est pas la mesure SUB-10 du tracker.
Aucune qualification de performance humaine, d'instrument tiers ou
d'hôte physique n'est revendiquée.
