# G4.3 — Intelligent Articulation Mapping

G4.2 est vert (50617274668) sur les deux plateformes et la concordance.
La qualification DI humaine G4.1 reste en attente. Aucun changement de
DSP, de détecteur acoustique, de timeline native, de MAIN, de G3.26 ou de
SUB-10. Cet outil étend le moteur SMF hors ligne G4.2, pas le routage
MIDI temps réel ni l'interface du plugin.

## Profils portables et versionnés

Lancer les commandes depuis le kit de QA (Python 3.12) :
```sh
python tests/di_articulation_mapping.py --init-profile mon-profil.json
python tests/di_articulation_mapping.py --validate-profile mon-profil.json
python tests/di_articulation_mapping.py --save-profile mon-profil.json --registry mes-profils
python tests/di_articulation_mapping.py --list-profiles mes-profils
```

Le modèle générique créé ne transmet aucune articulation automatique.
Définir l'identifiant stable, la révision, le fabricant, l'instrument
et les paramètres de transport. Les révisions déjà sauvegardées ne
sont pas écrasées. L'empreinte SHA256 est calculée sur la représentation
JSON canonique ; elle identifie la configuration, pas une certification.
Les profils restent user_configured_unverified, même après validation
syntaxique. Aucun mapping tiers propriétaire n'est livré ou prétendu
compatible. Consulter la documentation de la banque et faire un essai
physique avant utilisation.

Exemple de configuration **fictive**, à adapter à la banque cible :
```json
{
  "schema": 1,
  "id": "ma-basse",
  "revision": 1,
  "name": "Mon instrument",
  "manufacturer": "À préciser",
  "instrument": "À préciser",
  "profile_status": "user_configured_unverified",
  "transport": {
    "bpm": 120, "channel": 1, "velocity_percent": 100,
    "percussion_channel": 10, "percussion_velocity": 48,
    "bend_range_semitones": 2
  },
  "normal_keyswitch": 10,
  "switches": {"vib": 11, "lie": 12},
  "mapping": {"vibrato": "vib", "link_up": "lie", "link_down": "lie"},
  "percussion": {"ghost_like": 36},
  "conflict_mode": "abstain",
  "priority": []
}
```

Les six classes tonales peuvent être reliées à des commutateurs nommés.
Deux classes peuvent partager volontairement le même nom (ici lie).
Deux noms distincts ne peuvent pas accidentellement partager une touche.
Le keyswitch normal doit être distinct et les touches sont vérifiées
contre toutes les notes de la phrase. Les classes non tonales utilisent
uniquement une note de percussion explicite sur un canal séparé, ou
sont ignorées. Aucune invention de hauteur, aucune transposition.

## Arbitrage

- Les candidats supprimés par la fusion G3 ne sont jamais réactivés.
- Si plusieurs candidats éligibles ciblent une même origine, l'état
  normal est la solution par défaut en cas de conflit. Si leurs actions
  sont volontairement identiques (même switch nommé), une seule action
  est envoyée ; le représentant choisi dans l'audit n'est pas une
  reclassification du signal.
- Le mode explicit_priority exige une liste complète et sans doublon des
  classes tonales effectivement mappées. La priorité est une préférence
  de l'utilisateur, pas une comparaison des forces acoustiques.
- Un override explicite a priorité sur le choix acoustique. Il peut
  imposer un keyswitch de la liste même en l'absence de candidat, ou
  revenir à normal. Une note ambiguë n'est pas exportée ni corrigée.
  L'audit distingue les commandes manuelles des décisions acoustiques.

Les corrections restent dans un fichier séparé, lié au **SHA256 exact
des octets** du rapport natif. Exemple (remplacer l'empreinte par le vrai
SHA256, les origines et valeurs par des choix manuels) :
```json
{
  "schema": 1,
  "report_sha256": "<SHA256 du rapport natif original>",
  "manual": [{"origin": 2, "kind": "normal"}],
  "bends": []
}
```

Les points de pitch bend manuels suivent le schéma G4.2 (origin, tick,
cents). Ils ne sont jamais générés à partir d'une intensité heuristique.
Un report modifié, un override dupliqué, une origine hors limites,
une collision MIDI, une preuve incomplète ou un profil incorrect est
refusé. Les profils et exports ne réécrivent pas les données audio.

```sh
python tests/di_articulation_mapping.py --native-report analyse.json --profile mes-profils/ma-basse-r1.json --experimental-articulations --midi sortie.mid --audit audit.json
```

Ajouter --overrides corrections.json si désiré. Sans opt-in, un profil
qui transmet des keyswitches/percussions est refusé. L'audit conserve
l'identité de profil, la révision, les empreintes des données et du MIDI,
les choix d'arbitrage et le statut non qualifié. Les tests locaux
utilisent des rapports fabriqués uniquement pour contrôler la logique.
La CI rejoue un vibrato généré sur le moteur natif, sauvegarde/recharge
le profil, exporte le MIDI et vérifie la priorité de l'override normal
sans changement du nombre de notes. Les tests G4.2 restent exécutés.
Aucun test réel de Kontakt, SFZ, d'un instrument de basse ou de DAW
n'est revendiqué.
