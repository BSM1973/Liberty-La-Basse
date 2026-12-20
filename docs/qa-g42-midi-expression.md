# G4.2 — Advanced MIDI Expression Engine

G4.1 est en attente d'un corpus indépendant autorisé ; le build 50601141309
est vert. Le moteur acoustique, le DSP, SUB-10, MAIN et G3.26 restent
inchangés. Aucun résultat de performance humaine ni sortie MIDI temps réel
n'est revendiqué.

## Moteur hors ligne expérimental
Le script tests/di_midi_expression.py transforme les notes exactes de la
timeline native en un fichier Standard MIDI File format 0, PPQ 9600.
La table exacte des origines G3 (timeline de raffinement) est préférée à la
timeline antérieure, afin de préserver les identités de fusion.
Les temps source sont convertis à partir du taux d'échantillonnage et du
tempo explicite, sans grille musicale ni déplacement de notes. Les notes
ambiguës sont écartées et comptées. Les vélocités sont conservées par défaut ;
un gain de vélocité explicite est possible, dans la plage MIDI 1–127.
L'export n'est pas encore intégré au bouton de transfert de l'éditeur et
ne modifie pas la sortie MIDI déclarée du plugin.

Par défaut aucune articulation acoustique ne devient un événement MIDI.
L'option --experimental-articulations valide la provenance et l'arbitrage
G3, refuse les entrées incomplètes, et applique uniquement une table de
mapping explicite. Les keyswitches configurés ciblent une note source :
vibrato sur l'origine, glissé sur la première note, liés sur la dernière
note, réattaque uniquement si une nouvelle origine existe. Les conflits
sur une même note s'abstiennent. Un keyswitch normal explicite est requis
pour les autres notes ; aucune collision avec les notes musicales.
Les keyswitches sont émis avant la note au même tick SMF, relâchés un
tick plus tard ; la compatibilité des bibliothèques reste à vérifier.
Ghost/dead notes et percussions n'émettent rien sauf mapping volontaire
vers une note de percussion sur un canal séparé, jamais une hauteur
de basse inventée. Les pulses sont limités à la fenêtre d'évidence.

Les courbes de pitch bend sont **manuelles** : points en cents absolus
relatifs à la note, position en ticks 1/256 échantillon, origine explicite.
RPN 0 configure la plage, la valeur 14 bits est bornée, retour au centre
à la fin de la note avant la suivante. Aucun oscillateur de vibrato ni
glissé fictif n'est reconstruit à partir d'une amplitude ou d'un score
acoustique non calibré. Les courbes manuelles ne constituent pas une
mesure de l'expressivité réelle. Le futur moteur de mapping G4.3 devra
valider les profils d'instruments.

## Utilisation locale (kit DI QA)
Exécuter StyleUIQA --analyse-di avec densearticulation sur une prise
autorisée (WAV mono), sauvegarder le JSON UTF-8. Puis :

```sh
python tests/di_midi_expression.py --native-report analyse.json --midi notes.mid --audit audit.json
```

Pour export expérimental, ajouter --experimental-articulations
--profile profil.json. Exemple **illustratif seulement**, à adapter à
l'instrument destinataire ; ne pas supposer que les numéros sont universels :

```json
{
  "bpm": 120,
  "channel": 1,
  "velocity_percent": 100,
  "normal_keyswitch": 13,
  "keyswitches": {"vibrato": 12, "slide_up": 14, "link_up": 15},
  "percussion_channel": 10,
  "percussion_notes": {"ghost_like": 36},
  "percussion_velocity": 48,
  "bend_range_semitones": 2,
  "bends": []
}
```

L'audit identifie les événements mappés/non mappés, les notes ambiguës
écartées, les bends manuels et les empreintes des fichiers. Les nouveaux
fichiers ne peuvent pas écraser les sources ni les anciens exports.
Seuls les audits et fichiers MIDI issus des signaux générés CI sont
archivés ; aucun audio privé ni résultat de qualification physique.

## Tests
Autotest : temps et vélocités, rails 14 bits et reset, RPN, collision
keyswitch/notes, refus de mapping sans opt-in, canal de percussion séparé,
preuve brute/fusion, événement supprimé, entrée incomplète.
La CI ajoute trois analyses natives de signaux générés (vibrato, slide,
ghost) et vérifie que les notes de base demeurent identiques lorsque
l'export expressif est activé. Elle archive les SMF et audits pour les deux
plateformes. Aucun test de bibliothèque tierce ou de DAW physique n'est
déduit de ce build.
