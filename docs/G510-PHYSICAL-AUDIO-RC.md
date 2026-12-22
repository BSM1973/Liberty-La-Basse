# LIBERTY LA BASSE — G5.10 · Candidat de qualification sonore

**Qualification automatisée uniquement.** Version binaire 0.1.6.23 inchangée depuis G5.9, commit de référence G5.9 `36742ccdac79239f1581cb826b9d1e149f83775e` (CI 51117266675, quatre jobs verts). La qualification physique n'est pas déclarée réalisée. Le kit contient 27 références stéréo issues du véritable processeur natif et de la banque d'usine : 22 sélections d'articulation, cinq presets de mixage. Ces fichiers ne sont pas un corpus indépendant de jeu DI ni des captures de matériel physique.

## Installer pour tester
Utiliser uniquement les artefacts standards du même commit que qualification.json, jamais Hybrid Preview. Les ZIP de CI ne sont pas des installateurs notarisés/signés. La notarisation et la distribution via LIBERTY RELEASE CENTER sont des étapes indépendantes.

- Mac Apple Silicon : Standalone, AU dans Logic Pro, VST3 dans Bitwig.
- Windows x64 : Standalone et VST3 dans Bitwig.

## Protocole d'écoute et de mesure
1. Ouvrir un projet vide, à 48 kHz, buffer 128, tempo 120 BPM. Insérer LA BASSE sur une piste instrument, sans effet DAW ni normalisation. MIDI canal 1.
2. Pour les fichiers `art-0.mid` à `art-21.mid`, choisir dans le plugin l'articulation correspondant à l'ordre de la liste d'articulations (0 à 21, niveau DI neutre). Importer le MIDI au début du projet. Il contient deux notes, à 100 et 350 ms, vélocités 100 et 85, avec 25 ms de chevauchement. La dernière note s'arrête à 650 ms. Pour les transitions, tester aussi les deux directions et les intervalles en vrai jeu.
3. Pour `preset-0.mid` à `preset-4.mid`, choisir Jeu aux doigts, puis le preset MIXEUR correspondant : DI neutre, Studio clair, Chaleur vintage, Slap moderne, Rock saturé. Écouter les différences, le niveau, la dynamique, l'image stéréo et les queues. Les fichiers WAV de référence (PCM16, 48 kHz, stéréo, 108800 trames) illustrent le résultat natif attendu, pas une certification subjective.
4. Capturer l'audio du DAW sans normalisation, avec préroulage conservé et au moins 2,27 s de durée. Comparer à l'écoute et vérifier l'absence de signal avant 100 ms et après 2,15 s dans ce scénario. Vérifier également l'audibilité de la préécoute, du piano roll et du MIDI hôte, puis mute/solo de chaque voie, panoramique et quatre routages d'ambiance.
5. Sauvegarder puis rouvrir le projet. Vérifier preset, mixeur, FX et articulation. Répéter à 44,1 et 96 kHz et avec buffers 64/256/1024, puis tester arrêt et changement de projet. Mesurer les problèmes éventuels (clics, silence, saturation, latence, notes coincées).
6. Compléter une copie de qualification.json pour chaque hôte/format avec les tests réellement observés seulement (PASS, FAIL ou BLOQUÉ ; laisser NOT_TESTED sinon), les versions, les paramètres, les captures WAV et les remarques auditives. Ne pas modifier le manifeste natif. Aucun PASS de qualification physique ne peut être extrapolé depuis les résultats CI.

## Barrière de verrouillage
Le job final vérifie que tous les fichiers de référence G5.9 hors workflow et ajout au banc natif sont inchangés, puis compare les 27 PCM Mac/Windows à échantillon aligné, sans normalisation ni recalage. Limites : 12 unités PCM16 en écart maximal et 2 unités PCM16 RMS. Les cinq presets doivent produire cinq rendus distincts. Il conserve le contrôle MIDI et les empreintes des cinq binaires natifs. La CI n'est ni une mesure de latence physique ni une preuve de qualité musicale humaine. MAIN, DSP, SUB-10, G4.1 indépendante et toutes les validations antérieures sont préservés.
