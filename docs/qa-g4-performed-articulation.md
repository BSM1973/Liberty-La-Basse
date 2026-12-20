# G4.1 — Qualification des articulations sur DI jouées

G3.26 (build 50474312722) est vert sur macOS ARM64, Windows x64 et concordance.
La qualification physique est **en attente de données DI humaines autorisées**.
Le moteur G3 reste gelé, sans modification de DSP, MAIN, MIDI ou SUB-10.
Le test CI vérifie exclusivement les outils sur données générées.

## Préparer le corpus hors Git

- Enregistrer la basse directement en mono WAV PCM entier 16/24 bits, sans ampli,
  effet, normalisation, montage temporel, rééchantillonnage ni écrêtage.
  44,1 / 48 / 96 / 192 kHz, extraits de 30 secondes maximum.
- Prévoir notes isolées, phrases mixtes, jeu aux doigts, médiator, slap/pop,
  vibratos, glissés, liés, réattaques, ghost/dead notes et percussions.
  Inclure des négatifs audibles (notes stables, bruit de corde non musical) et du silence.
- Séparer les sessions et bassistes de développement des bassistes réservés
  (heldout). Ne pas consulter les prédictions pour constituer les références.
  Un deuxième annotateur indique les événements acoustiques observables,
  non la seule intention de jeu. Consigner l'incertitude et les désaccords.
- Copier le modèle JSON dans un répertoire local privé. Ne jamais committer
  les WAV, les autorisations, les identifiants réels ou les rapports privés.
- Autorisation explicite pour évaluation commerciale et annotations complètes
  indépendantes. Les déclarations sont contrôlées syntaxiquement, pas vérifiées
  juridiquement par le programme. Conserver les preuves séparément.

Un élément du tableau clips (exemple fictif, à remplacer intégralement) :

```json
{
  "id": "clip001",
  "file": "clip001.wav",
  "sha256": "<empreinte SHA256 du WAV>",
  "performer": "p01", "session": "s01", "instrument": "b01", "annotator": "a01",
  "strings": 4, "sample_rate": 48000, "split": "heldout",
  "source_type": "performed_di",
  "permission": "<à confirmer>",
  "annotation_independent": false, "complete_annotations": false,
  "annotation_method": "<méthode indépendante>",
  "annotations": [
    {"kind": "reattack", "event_sample": 24960, "uncertainty_ms": 3,
     "origins": [{"pitch": 40, "anchor_sample": 20000}, {"pitch": 40, "anchor_sample": 28000}]}
  ]
}
```

Calculer le SHA256 avec `shasum -a 256 fichier.wav` (Mac) ou
`Get-FileHash fichier.wav -Algorithm SHA256` (PowerShell, convertir en minuscules).
Une fois réellement autorisées, utiliser permission commercial_evaluation_authorized,
et passer les deux déclarations d'annotation à true. Le manifeste ne peut être
marqué reference_frozen_before_analysis: true qu'après gel des références.
Les coordonnées sont en échantillons, à partir de zéro, du WAV original.
Les neuf classes sont vibrato, slide_up, slide_down, link_up, link_down,
reattack, ghost_like, dead_like, percussive_candidate. Les trois premières
utilisent start_sample/end_sample au lieu de event_sample. Chaque événement
possède deux ancres de notes (hauteur MIDI et échantillon à l'intérieur de la
note), indépendantes des ID du moteur. Pour un événement non tonal, les ancres
sont les notes voisines avant/après, ou null en l'absence de voisin. Pour un
vibrato, la même ancre est répétée. Tableau annotations vide uniquement pour
une référence négative complète.

## Exécuter sur chaque plateforme

Utiliser StyleUIQA issu du même code G4.1 (moteur G3.26 inchangé), build Release,
sans preview hybride. Utiliser exactement les mêmes octets du corpus et
du manifeste sur les deux plateformes. Conserver le SHA du commit de build
et des binaires avec les résultats.

```sh
python tests/di_articulation_performed.py --manifest /chemin/prive/manifest.json --exe /chemin/StyleUIQA --platform macOS-ARM64 --report mac-report.json
```

Sur Windows, utiliser StyleUIQA.exe et --platform Windows-x64. Comparer localement :

```sh
python tests/di_articulation_performed.py --compare mac-report.json windows-report.json --report g41-concordance.json --require-pass
```

Diagnostic 35 ms (points), seuils G3 inchangés pour le recouvrement des
intervalles; le comptage strict des points utilise une affectation indépendante
avec erreur absolue + incertitude <= 10 ms. Vérifier les origines par hauteur
et ancre, les suppressions, les abstentions explicites de la table d'origine,
les faux positifs et les faux négatifs, séparément par split. Une abstention
sur une référence positive reste une omission. Aucun résultat de précision
n'est calculé lorsque le dénominateur est nul.

Critères préliminaires de passage proposés pour le corpus heldout : au moins
3 bassistes, 2 instruments, 4 et 5 cordes, les quatre fréquences, 12 extraits
négatifs, 10 références par classe et 2 bassistes par classe. Zéro FP/FN,
zéro positif brut sur les négatifs, tous les points dans la limite de 10 ms
avec incertitude, incertitude <=5 ms pour les références. Ils ne constituent
pas une preuve statistique générale. Le comparateur exige les mêmes
références, empreintes, décisions et rattachements, écart inter-OS <=1 ms
(points), <=2 ms (fenêtres), <=1 unité de force heuristique. Avec
--require-pass, une couverture insuffisante ou un échec produit un code
de sortie non nul. Sans cette option, le rapport diagnostic est écrit
même si les critères ne sont pas atteints.

Le résultat candidate_for_manual_review nécessite encore la vérification
humaine des droits, références, corpus et provenance des exécutables.
Aucune certification humaine, SUB-10 globale ni activation production
n'est déclarée. G4.2 ne commence qu'après examen de la qualification réelle.

## Sous-étape G4.1 — corpus exploratoire public CC0

Le corpus public sélectionné comprend six WAV mono PCM 24 bits / 44,1 kHz :
quatre prises directes documentées et éditées pour Growlybass (deux tenues,
deux frottements au médiator), et deux véritables ghost notes de Black And
Blue Basses (la chaîne DI non traitée reste à confirmer). Les attributions,
licences CC0, révisions et empreintes exactes sont dans
tests/fixtures/g41-public-cc0/NOTICE.md et manifest.json. Deux WAV Fashionbass
en 32 bits flottants ont été écartés plutôt que convertis. Les corpus
Fraunhofer assortis d'une clause non commerciale ne sont pas utilisés.

La CI exécute le même analyseur natif gelé G3 sur les originaux, archive
les notes, origines, candidats retenus/supprimés et abstentions, puis compare
les résultats macOS et Windows. Les différences sont rapportées même si
elles ne sont pas certifiables comme erreurs de reconnaissance ; le diagnostic
ne constitue pas un nouveau seuil de réussite G3. Les références ne sont que
des catégories de bibliothèque, pas une annotation exhaustive et indépendante
des coordonnées acoustiques. Ne pas calculer de score FP/FN ni de SUB-10 réel.
La qualification physique complète G4.1 reste ouverte ; les critères
heldout et l'autorisation ne sont pas modifiés.

### Correction de reproductibilité inter-OS

Le run 50482681805 a réussi les analyses natives sur les deux plateformes,
mais la comparaison a échoué sur l'empreinte du manifeste JSON : le checkout
Windows avait converti LF en CRLF. Le manifeste est désormais explicitement
LF et les WAV binaires via .gitattributes. La vérification stricte SHA-256
reste obligatoire ; les auto-tests rejettent un manifeste CRLF et une
empreinte incorrecte. Un checkout local simulant core.autocrlf=true a conservé
les empreintes du manifeste et des six WAV. La relecture des deux rapports
historiques, après vérification de leur seule différence d'encodage du
manifeste, donne une concordance sans différence. Cette relecture ne remplace
pas un nouveau run CI. Aucun candidat d'articulation retenu n'a été observé
dans les six prises sur les deux plateformes ; cette observation, notamment
pour les ghost notes, appelle une annotation indépendante, et ne constitue
ni un taux de faux négatifs certifié ni une qualification humaine.

## G4.1 — investigation des attaques étouffées DI

Le build 50485113278 a validé le correctif inter-OS. Le nouveau corpus
Swagbass CC0 contient sept WAV d'origine (quatre cordes étouffées, un slap
étouffé, deux bruits de doigté) provenant d'une Ibanez BTB-400QM enregistrée
directement selon le readme de l'auteur. Ils complètent les six WAV
précédents : 13 prises publiques, dont neuf documentées directes. Voir
tests/fixtures/g41-swagbass-di/NOTICE.md. Les deux ghost notes Black And Blue
restent de provenance DI non confirmée. Swagbass est édité pour une banque
de samples : une corde étouffée isolée n'est pas une ghost note
contextualisée et les bruits de doigté ne sont pas des négatifs exhaustifs.

Le diagnostic PCM indépendant de la segmentation examine la zone autour
du pic même si une origine tonale la recouvre : enveloppe, durée relative,
rugosité, périodicité précoce/tardive, rapport de décroissance et censure
par les bords. La classification de tri expérimental ne modifie aucun
événement natif. Elle signale uniquement une forme transitoire à examiner,
pas une intention musicale. Les seuils de tri sont provisoires et leur
sélectivité n'est pas validée. Les rapports natifs conservent les origines,
décisions G3 et les descripteurs du signal.

Résultats locaux sur les WAV : trois des cinq sons étouffés présentent une
forme compacte (22,95–42,90 ms), deux environ 8,98 ms, et tous cinq touchent
le bord initial du sample. Le rapport de queue sur pic est compris
entre 0,01419 et 0,06291. Le bruit de doigté rr1 entre lui aussi dans la
catégorie compacte ; rr3 est sous le seuil signal du diagnostic. Les deux
ghost notes de la banque précédente ne sont pas compactes selon ces
critères : l'une a une queue importante, l'autre présente une périodicité
tardive de 0,96801. Ces mesures ne sont pas des durées de jeu annotées.
Elles motivent l'étude future du contexte et des attaques brèves, sans
abaisser le seuil de 12 ms ni lever les veto d'isolation/tonalité de G3.6.
Aucun FP/FN, aucune latence réelle ni validation physique n'est déclaré.

## G4.1 — Advanced Contextual Ghost Note Discrimination

Le run 50488443477 est vert ; les deux rapports des 13 prises publiques
concordent, aucun candidat natif retenu. Nouveau diagnostic contextuel
hors production : 16 séquences de développement assemblées à partir des
WAV DI documentés. Les formes d'onde réelles sont assemblées avec
silences, gains rationnels, extraits de notes tenues et fondus de 15 ms
aux fins des extraits coupés. Les coordonnées de montage et empreintes
PCM sont renseignées à des fins d'audit uniquement ; le diagnostic
parcourt le signal complet sans recevoir la position ni la catégorie
du son inséré. Il exige deux voisins périodiques proches, compare les
niveaux relatifs, la décroissance et la périodicité, et regroupe les
fragments de décroissance dans les 35 ms (risque d'abstention en jeu rapide).
Les décisions sont des catégories de revue, jamais des notes MIDI.

Sur les 16 assemblages locaux, les quatre sons de cordes étouffées à
1/8 du niveau d'origine donnent une hypothèse contextuelle, dont une
courte. Le slap et le son étouffé fort restent des transitoires forts ;
sans voisinage la décision est indisponible. Les deux courts extraits
tonals (dont un atténué) sont écartés par le veto tonal. Le bruit de
doigté amplifié et extrait sur 250 ms est classé long, mais sa version
raccourcie à 90 ms produit une hypothèse contextuelle ambiguë. Ce
contre-exemple est archivé expressément comme collision de revue sur
un témoin, pas comme faux positif musical certifié. Aucun score de
performance ne peut être extrapolé. Les données de développement ont
servi à définir les seuils ; aucune généralisation n'est démontrée.

La CI exécute aussi les deux modes natifs immuables sur ces montages,
archive leurs origines et candidats ainsi que les mesures de revue,
puis compare macOS et Windows. La qualification physique exige toujours
des phrases DI continues annotées indépendamment. MAIN, DSP, G3.26
et SUB-10 ne sont pas modifiés.

## G4.1 — Advanced Ghost Note & Finger Noise Separation

Le run 50491859862 est vert. Ajout de sept WAV CC0 Swagbass différents,
dont quatre cordes étouffées et trois bruits de doigté : 20 enregistrements
publics, 16 documentés DI, toujours sans annotation indépendante.
Le diagnostic conserve les 16 montages précédents et ajoute 13 montages
(29 au total) : quatre étouffés, trois doigtés complets, trois découpes
pré-pic et trois découpes abruptes au pic. Les gains sont rationnels et,
pour les doigtés, ajustés vers un pic de 0,018 RMS avec plafond à 64x.
Les découpes/fondus sont explicitement archivés ; les coordonnées ne sont
jamais transmises au diagnostic. Les empreintes PCM lient les rapports.

Une revue morphologique indépendante du type de source mesure la montée
du RMS local à 10%/50% du pic, et l'écart début de zone/pic. Les seuils
expérimentaux ont été définis sur les anciens montages : montée <=12 ms
et début/pic <=18 ms pour une forme impulsive ; montée >=22 ms ou
début/pic >=30 ms pour une attaque graduelle. Les zones intermédiaires
ou les bords non observables restent ambiguës ; les veto contextuels
précédents restent obligatoires.

Résultats locaux : le témoin doigté précédemment ambigu est désormais
en revue graduelle (montée 46,89 ms, début/pic 50,29 ms). Les quatre
anciennes et quatre nouvelles cordes étouffées à 1/8 donnent une revue
impulsive ; les trois doigtés pré-pic donnent une revue graduelle.
Un des trois doigtés abruptement découpés au pic (rr5) donne encore une
revue impulsive : cette collision est explicitement conservée dans
le rapport et l'auto-test. Les autres sont écartés par la décroissance.
Les valeurs très courtes des cordes étouffées peuvent refléter le
montage édité de la banque. Ce diagnostic ne prouve ni séparation
universelle ni latence de 10 ms ; aucune activation de production.
La CI archive les décisions natives et expérimentales sur les deux OS,
en réutilisant le rapport contextuel du même exécutable pour les 16
montages précédents. MAIN, G3.26, DSP et SUB-10 restent intacts.

## G4.1 — Advanced Spectral & Temporal Ghost Note Discrimination

Le run 50500639715 est vert et son artifact de concordance confirme
la même collision doigté rr5 sur les deux OS. Le corpus physique public
reste inchangé : 20 enregistrements (16 de provenance directe documentée).
Le diagnostic ajoute 12 variantes de stress aux 29 assemblages antérieurs,
soit 41 montages/variantes. Les variantes sont des transformations
numériques (demi-gain, filtre passe-bas entier de premier ordre
approximativement 740 Hz et 250 Hz), pas de nouvelles prises réelles.
Le DSP du plugin n'est pas modifié.

Calcul spectral indépendant de la catégorie : fenêtre de Hann de 1024
échantillons, FFT radix-2 de 2048 points (zéro-remplissage), après retrait
de la moyenne. Mesures à 0, 15, 35 et 60 ms après le pic ; fractions
d'énergie par bande, énergie normalisée au-dessus de 800 Hz, centroïde
et décroissance. Fenêtres limitées avant la zone détectée suivante,
abstention lorsque l'énergie ou les fenêtres sont insuffisantes.
Aucun veto contextuel ou morphologique n'est levé. Le tri est une revue
acoustique hors production et non un classifieur de jeu humain.

Sur les 8 cordes étouffées de développement, la revue impulsive à
décroissance basse fréquence est préservée. Le témoin doigté rr5 non
filtré présente 12,37 % d'énergie au-dessus de 800 Hz à l'attaque et
12,59 % à +35 ms ; il passe en revue large bande persistante, même à
demi-gain. Le filtrage ~740 Hz fait réapparaître une ambiguïté spectrale
(3,76 % puis 2,51 %, rebond après +15 ms). Le filtre sévère ~250 Hz
efface suffisamment les indices pour recréer une collision avec la
catégorie de décroissance basse fréquence. Ce contre-exemple est
explicitement attendu par le test. Les seuils de revue sont réglés sur
ces exemples de développement ; ils ne sont pas validés en général.

La CI réutilise les origines/candidats natifs vérifiés du rapport
finger du même build pour les 29 assemblages de base et compare le
diagnostic sur les deux OS. Les 12 variantes n'ont pas de résultat
natif revendiqué. La qualification physique indépendante sur une
performance DI continue, plusieurs bassistes et instruments reste
bloquée. Les fichiers G3.26, MAIN, DSP et SUB-10 restent inchangés.

## G4.1 — Advanced Spectral Robustness & Adaptive Confidence

Le run 50505654341 est vert ; la concordance confirme la collision
sous filtre global ~250 Hz. Deux notes tenues Swagbass CC0 originales
complètent le corpus (22 WAV dont 18 documentés DI), sans nouvelle
annotation humaine. Le moteur expérimental calcule un indice de
disponibilité spectrale sur les attaques et corps des deux notes
périodiques voisines identifiées par le diagnostic. Il exige des
fenêtres valides, une présence haute fréquence et une marge par rapport
aux seuils spectraux. L'indice 0–1 est une marge heuristique et une
mesure d'observabilité, jamais une probabilité ni un score de précision.
Une faible bande passante, des marges faibles, ou une source ambiguë
font abstention. Aucun veto des étapes précédentes n'est levé.

51 cas de développement : 41 précédents et 10 nouveaux assemblages
de stress. Les nouveaux voisins sont deux notes sombres, deux notes
brillantes, ou les nouvelles références Swagbass ; deux filtrages
(~740 et ~250 Hz) sont également appliqués au transitoire seul, pas
aux voisins. Les modifications et empreintes sont explicites, le
diagnostic ne reçoit ni les positions de montage ni les labels.

Le cas doigté rr5 à filtre global sévère devient une abstention de
bande passante, tout comme une vraie corde étouffée sous ce filtre :
la prudence réduit aussi la couverture. Les références sombres
font abstention ; les paires brillantes préservent les revues
conditionnelles. Les nouveaux voisins Swagbass n'établissent pas
la revue contextuelle initiale. Un filtre appliqué au seul doigté,
avec des voisins brillants, recrée encore une revue conditionnelle
étouffée : ce contre-exemple est archivé et attendu par les tests.
Les seuils sont exploratoires et aucune séparation universelle ni
latence physique ne peut être extrapolée. Les variations de micros
physiques restent à documenter sur plusieurs instruments/bassistes.
Les 29 montages initiaux conservent leurs décisions natives archivées ;
les variantes n'ont pas de résultat natif revendiqué. La CI compare les
deux plateformes. MAIN, DSP, G3.26 et SUB-10 restent intacts.

## G4.1 — Advanced Multi-Evidence Ghost Note Validation

Le run 50509546572 est vert, avec concordance des rapports. Huit nouveaux
WAV CC0 Fashionbass (Killer KB-Simmony, cordes rondes, DI micro manche)
complètent le corpus : 30 prises publiques, 26 de provenance directe
documentée. Il s'agit d'un autre instrument que Swagbass mais du même
bassiste documenté D. Smolken. Les fichiers originaux IEEE Float 32 bits
sont conservés ; lecture RIFF vérifiée et conversion uniquement des
montages en PCM24 après gain rationnel, sans écrêtage. Les extraits sont
mis à niveau vers ~0,020 RMS de pic, sans assertion d'une vélocité réelle.

Le nouveau contrôle conjoint exige le contexte, la morphologie
impulsive, les indices spectraux et la marge adaptative. Ce sont des
indices interdépendants, pas des modèles statistiques indépendants.
Une origine tonale native qui contient le pic impose l'abstention en
cas de consensus expérimental. L'absence de candidat natif ne vaut
pas corroboration. Aucun cas n'autorise une activation en production.

74 cas : 51 précédents, 19 nouveaux montages Fashionbass et 4 variantes
numériques. Les 4 cordes étouffées et le strum sont testés complets
(750 ms) puis en extrait de 250 ms pour éviter qu'une longue queue de
silence repousse le contexte au-delà de sa fenêtre. Les doigtés sont
testés complets, pré-pic et coupés au pic. Les seuils précédents ne sont
pas modifiés à partir de ce second instrument.

Résultats locaux hors exécutable natif : aucun consensus sur les 4
cordes étouffées en montage complet ; en extrait court deux (G et D)
sur quatre donnent un consensus expérimental, les autres s'abstiennent.
Les 3 doigtés pré-pic restent graduels ; aucun montage doigté Fashionbass
ne donne de consensus étouffé. Ce n'est pas une précision mesurée ni
une garantie de zéro faux positif : les catégories de banque et
l'absence de contexte physique ne sont pas des annotations de jeu.
La collision précédente Swagbass rr5 avec filtrage local sévère reste
explicitement ouverte. La CI analyse les 19 montages Fashionbass dans
les deux modes natifs immuables, conserve les résultats des 29 montages
antérieurs et compare les deux OS. Les variantes restent hors production.

La suite nécessite des phrases DI continues indépendamment annotées
avec plusieurs bassistes et instruments, y compris ghost/dead notes
faibles, frottements, notes courtes et silence, sans filtrage puis avec
variations de chaîne documentées. Ne pas modifier MAIN, DSP, G3.26
ou SUB-10, ni extrapoler la latence humaine.

## G4.1 — Independent Performed DI Qualification

Run 50530635891 : macOS ARM64, Windows x64 et concordance verts.
Ce résultat concerne les montages publics précédents, pas du jeu DI
indépendamment annoté. Le corpus physique indépendant reste **bloqué** :
aucune prise répondant à tous les critères n'a été admise à cette étape.

Sources examinées (20 décembre 2026) :
- IDMT-SMT-Bass-Single-Track, 17 lignes musicales annotées dont dead notes,
  https://zenodo.org/records/7544099 ; conditions publiées par Fraunhofer :
  https://www.idmt.fraunhofer.de/en/publications/datasets/bass_lines.html
  (CC BY-NC-ND 4.0). Exclu de cette QA commerciale sans accord explicite.
- IDMT-SMT-Bass, https://zenodo.org/records/7188892 : notes isolées,
  même restriction non commerciale, non admissible comme phrases.
- GADA, https://gingerpianist.github.io/GADA_demo_page/ : plusieurs
  instrumentistes et prises directes, mais notes/accords, pas de référence
  indépendante de ghost notes en phrase établie.
- TONE3000, https://github.com/tone-3000/tone3000-plugin/blob/main/plugin/docs/model-latency.md :
  exemples de DI musicale, droits sur les WAV et annotations d'articulations
  non établis. Ne pas les intégrer par simple présomption de licence du code.

Le nouvel outil di_articulation_independent.py complète le scorer gelé,
sans aucun changement de seuil ou de DSP. Il exige un manifeste privé,
un troisième reviewer distinct des bassistes et annotateurs, les empreintes
des preuves de capture, d'autorisation et d'annotation, et des déclarations
de DI brute continue, non assemblée, non issue des corpus de développement.
Il détecte le PCM identique même si l'enveloppe WAV change (pas les
quasi-doublons). Les déclarations et l'indépendance réelle restent à auditer
manuellement ; les empreintes ne prouvent pas à elles seules la véracité.

Compléter di-independent-manifest.template.json avec les champs de clips
décrits plus haut. Ajouter à chaque clip un objet provenance :

```json
{
  "continuous_unedited_di": false,
  "no_processing": false,
  "no_isolated_sample_assembly": false,
  "not_previous_development_audio": false,
  "capture_evidence_sha256": "",
  "authorization_evidence_sha256": "",
  "annotation_evidence_sha256": "",
  "role": "continuous_phrase"
}
```

Ne mettre true et les empreintes qu'après contrôle réel des preuves,
gardées hors Git. Pour les négatifs, employer les rôles finger_noise,
string_noise, stable_notes, silence, avec tableau annotations vide.
Pour les phrases, conserver au moins quatre secondes et toutes les
annotations d'articulation, y compris les négatifs entre événements.
Le seuil de couverture supplémentaire exige au moins 6 phrases heldout,
3 bassistes, 2 instruments, 10 références par classe ghost_like/dead_like/
percussive_candidate réparties sur au moins 2 bassistes par classe, et
3 extraits par rôle négatif. Les critères complets du scorer précédent
restent applicables pour la qualification globale. Ces minima sont
des exigences de protocole proposées, pas une preuve statistique.

Sur la machine privée, avant toute prédiction, geler le manifeste :

```sh
python tests/di_articulation_independent.py --freeze --manifest corpus/manifest.json --report frozen.json
python tests/di_articulation_independent.py --evaluate --manifest corpus/manifest.json --frozen frozen.json --exe /chemin/StyleUIQA --platform macOS-ARM64 --report mac.json
python tests/di_articulation_independent.py --compare mac.json windows.json --manifest corpus/manifest.json --frozen frozen.json --report concordance.json
```

Exécuter la deuxième commande sur Windows avec le binaire et la plateforme
correspondants. Rapports privés uniquement. Un corpus insuffisant peut
produire un rapport de gel avec code de sortie 1 ; il ne peut pas passer
à l'exécution native par cet outil. Le comparateur lie chaque référence
au manifeste local gelé et utilise le comparateur natif existant.
Les rapports ne peuvent pas écraser les entrées ni les résultats précédents.
La provenance effective des builds doit être validée à partir des kits CI.
Le CI exécute uniquement les cas de logique générés, notamment refus des
doublons PCM, annotations non indépendantes, données insuffisantes et
références falsifiées. Aucune mesure humaine, aucun zéro faux positif et
aucune latence physique ne sont revendiqués.

## G4.1 — Independent DI Corpus Acquisition & Physical Benchmark

Le run 50595866113 est vert sur macOS ARM64, Windows x64 et concordance.
Aucun nouveau fichier annoté éligible n'a été acquis ; ne pas assimiler
ce build à une mesure de performance physique. Les pistes CC0 cabled_mess
(https://freesound.org/people/cabled_mess/sounds/396121/) et silver887
(https://freesound.org/people/silver887/sounds/530224/) sont des notes
isolées. YellowTree Bass Groove #69 (CC BY 4.0,
https://freesound.org/people/YellowTree/sounds/811772/) est un extrait
stéréo joué sur basse réelle mais sans preuve d'une DI mono brute ni
annotations indépendantes. Les autres corpus examinés précédemment
restent exclus. Demander l'autorisation écrite à l'ayant droit IDMT
pour l'usage de QA commerciale des 17 lignes annotées ; vérifier ensuite
la chaîne de capture, les identités pseudonymes distinctes, les droits
et l'adéquation des annotations avant toute admission. Aucun téléchargement,
licence ni accord n'est réputé acquis.

### Capture originale — session courte de démarrage

Ne pas publier le corpus ni les preuves. Enregistrer en mono PCM24,
directement dans une interface, instrument seul, sans normalisation,
compresseur, gate, EQ, ampli ou clic imprimé. Garder les prises d'origine
continues, sans collage, entre 4 et 30 secondes pour les phrases.
Les négatifs peuvent être plus courts. Identifier les instruments,
accordages, cordes, micros, interfaces et sessions. Ne pas convertir
les prises à d'autres fréquences pour simuler de nouvelles captures.

Plan minimal proposé, pour **chacun de 3 bassistes heldout distincts** :
- 2 grooves de 15 à 20 s : alternance de notes normales, ghost notes
  faibles/fortes, dead notes et percussions de cordes, tempi différents.
- 4 négatifs distincts : frottements de doigts sans attaque voulue,
  bruits de corde sans note percussive voulue, notes stables, silence
  de la chaîne DI réelle.
- Ajouter des prises et instruments jusqu'à atteindre les minima par
  classe et fréquence du protocole global. Utiliser au moins deux
  instruments, 4 et 5 cordes ; capturer aux quatre fréquences natives
  44,1/48/96/192 kHz pour le passage global.
- Les annotations sont faites après capture par une personne distincte
  de tous les instrumentistes, sans consulter les sorties du moteur,
  puis validées par un reviewer indépendant. Le schéma d'annotation
  reste celui du protocole G4.1 existant. Les noms suggérés de prises
  ne sont jamais des labels d'événements.
- Garder au moins 10 références de chacune des 3 classes non tonales
  réparties entre au moins 2 bassistes ; viser une incertitude
  d'annotation <=5 ms, sans corriger artificiellement les références.

Avant annotation, inventorier le répertoire privé original :

```sh
python tests/di_articulation_acquire.py --capture-dir /chemin/prive/corpus --report /chemin/prive/inventory.json
```

L'inventaire détecte les formats incompatibles, PCM tronqué, échantillons
aux rails numériques, zéro numérique exact et doublons de conteneur ou
PCM. Un échantillon aux rails ne prouve pas à lui seul un écrêtage
analogique ; une chaîne silencieuse ne doit pas être remplacée par du
zéro synthétique. Un WAV court peut être utilisé pour un négatif après
audit, non comme phrase continue. Les fichiers restent intacts. Le
rapport ne préremplit aucune autorisation, identité ni annotation ;
format_candidates ne signifie pas qualification. Il ne contient ni
prédiction, ni métrique physique.

Après acquisition et revue : compléter le manifeste indépendant, geler
les empreintes, exécuter exactement le même corpus sur les deux kits
natifs Release, comparer les résultats. Publier uniquement des agrégats
autorisés, conserver le statut bloqué si la couverture est insuffisante.
La CI vérifie exclusivement la logique sur WAV générés. MAIN, DSP,
SUB-10 et G3.26 restent inchangés.
