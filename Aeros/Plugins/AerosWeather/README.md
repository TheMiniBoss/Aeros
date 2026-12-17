# Aeros Weather — plugin Unreal Engine 5.8

Système de météo et de catastrophes naturelles **réaliste et optimisé**. Ce n'est pas un système d'effets scriptés : un **moteur thermodynamique** tourne en arrière-plan (thread dédié). L'état de l'atmosphère (température, humidité, pression, vent) produit des instabilités (CAPE), qui déclenchent nuages, pluie, neige, grêle, orages, supercellules, tornades et ouragans. Les visuels et les dégâts ne font que lire ces données.

> Statut : version 0.4 (catastrophes naturelles + météo réelle). Le cœur de simulation est compilé et testé hors moteur (21 tests : scénarios, déterminisme, crue, tsunami, sable, cendres, blizzard). La partie Unreal (acteurs, rendu, réseau, HTTP) n'est **pas compilée de mon côté** : prévoir quelques corrections au premier build.

---

## Démarrage rapide

1. Ouvrir `Aeros.uproject` (UE 5.8). Accepter la compilation des modules.
2. **Démo immédiate** : n'importe quel niveau (même vide) → *World Settings* → *GameMode Override* = `AerosDemoGameMode` → **Play** (menu : démo jouable ou démo technique, voir plus bas). Le mode démo construit le ciel, le soleil, le brouillard, un **paysage procédural** (collines, montagnes enneigées, lacs, plages, mer, désert), des caisses physiques, un volcan (cône de secours), le contrôleur météo et le radar.
3. **Démo complète** : *Tools → Execute Python Script…* → `Plugins/AerosWeather/Content/Python/aeros_setup.py`.

### Que fait le script Python ?

Les matériaux et les cartes sont des fichiers binaires (`.uasset`, `.umap`) que seul l'éditeur sait écrire. Le script les crée une fois dans `/AerosWeather` :

| Asset | Rôle |
|---|---|
| `Materials/MPC_AerosWeather` | Material Parameter Collection remplie par le plugin à chaque image (mouillé, neige, cendres, crue, secousse…) |
| `Materials/T_AerosDefaultWeather` | petite texture linéaire par défaut (nécessaire au matériau nuages) |
| `Materials/M_AerosVolumetricCloud` | nuages volumétriques pilotés par la simulation : champ de cumulus cellulaire (bases plates, sommets en tourelles creusés façon Nubis), tours d'orage, enclumes, nuages en plateau, bruits 3D Perlin-Worley du moteur (un seul canal, étiré sur 0-1) |
| `Materials/M_AerosCloudShadow` | fonction de lumière du soleil : ombre des nuages du rendu maison (lit la carte de transmittance `AerosCloudShadowMap`, fondu au bord des 100 km) |
| `Materials/M_AerosGround` | sol du paysage : herbe / sable / roche / neige (masques en couleur de sommet), qui se mouille, s'enneige, blanchit sous la grêle, grisit sous la cendre |
| `Materials/M_AerosSea` | mer et lacs opaques (un plan au niveau de la mer), petites vagues qui bougent |
| `Materials/M_AerosWater` | eau translucide des crues, ondes de tempête et tsunamis |
| `Materials/M_AerosEmissive` | lueur sans éclairage (secours) |
| `Materials/M_AerosTornadoFunnel` | entonnoir de tornade : stries en rotation, bords doux, fondu par couleur de sommet |
| `Materials/M_AerosLightning` | canal d'éclair : lueur × luminosité par segment (custom data d'instance) |
| `Materials/M_AerosShaft` | volume translucide doux : rideau de pluie / grêle sous les orages |
| `Maps/L_AerosDemo` | carte démo avec *GameMode Override* = `AerosDemoGameMode` |

Chaque étape est indépendante : à la fin, l'Output Log affiche `[Aeros] SUMMARY` avec OK / FAILED pour chaque asset. Sans le script, la démo marche quand même (nuages du moteur, sol sans couleurs ni détail, mer unie, pas de rideau de pluie).

Sans ouvrir l'éditeur : `UnrealEditor-Cmd.exe Aeros.uproject -run=pythonscript -script=<chemin>/aeros_setup.py -unattended -nullrhi` (l'étape carte échoue dans ce mode, les matériaux sont bien créés).

### Démo jouable : Chasseur d'orages

**Play** ouvre un menu : *Chasseur d'orages*, *Démo technique (vol libre)*, *Quitter* (Z/S ou flèches, Entrée). `-AerosTech` (ou toute option `-AerosTour…`) démarre directement dans la démo technique. Retour au menu depuis la démo technique : **Retour arrière**.

Une fin d'après-midi de supercellules (16 h → 20 h 30, temps ×2 : les orages filent à ≈ 30 m/s à l'écran, le véhicule monte à 300 km/h ; la journée peut durer 2 h 15, la pause permet de la finir). On conduit un véhicule au sol, on rejoint **l'unique supercellule** (radar zoomé à 30 km), on l'approche par le côté et on photographie ce que le ciel donne. **La journée finit quand l'orage meurt** (15 s sans orage), au coucher du soleil, ou depuis la pause.

* **Briefing** : le scénario *Supercellules* tourne en accéléré depuis 15 h 15 pendant qu'on lit les règles (≈ 1 min : à ×600 la simulation ne fait que ×40-100). **Un seul orage** : au début du briefing la naissance spontanée des orages est coupée et ceux en cours effacés (`SetConvectionControl(0, true)`), puis une bulle chaude, 8-16 km du joueur, sur la plaine basse (pas les montagnes : la base de l'orage passait sous le relief), de préférence à l'ouest, fait naître la supercellule (relancée si rien ne pousse). Pas de tornade pendant le briefing : on voit la première descendre. Le briefing part de 14 h 30 et dure ≈ 10 s (avec un seul orage la simulation suit vraiment ×600) ; il attend une supercellule **mûre** (mésocyclone, enclume au-dessus de 10 km, une heure d'âge) : Entrée part alors tout de suite, sinon départ à 16 h (au plus tard 2 min). Départ à ≈ 20 km de l'orage, sur son flanc droit (sud-est), au sec dans un rayon de 5 km. Les tornades ne peuvent naître qu'après 45 s de conduite. Retour au menu ou à la démo technique : tout est remis (naissance des orages, tornades, portée du radar).
* **Tornades** : pendant la journée, le plugin tente une tornade toutes les 60 s simulées par supercellule critique au lieu de 600 s (`TornadoCheckInterval`, remis à la fin) : à ×2, une tentative toutes les 30 s, sinon il fallait attendre 5 min réelles par essai.
* **Points** (`AerosChaseRules.h`, testés hors moteur) : tornade (100 × (EF+1), bien plus près de 2 km, plus rien au-delà de 20 km), nuage-mur, éclair pris au bon moment (dans les 0,6 s), supercellule entière vue de 10 à 80 km, traversée d'un cœur de grêle (> 2 cm). Le sujet doit être dans le quart central du cadre, **vu** (pas caché par une colline ou une dune : tracé contre le relief) et **pas noyé dans la pluie** (la visibilité est la pire rencontrée sur la ligne de visée). Une seule photo compte par sujet : une meilleure ajoute la différence.
* **Dangers** : vents de tornade (> 35 m/s, ils poussent aussi le véhicule), grêle > 2 cm, foudre à moins de 300 m, routes inondées (> 0,4 m). Hors danger le véhicule se répare lentement. Détruit : pénalité d'un quart du score, nouveau véhicule à 8 km.
* **Rangs** : Débutant, Observateur (400), Chasseur (1200), Chasseur confirmé (3000), Chasseur légendaire (6000).
* **Interface** : heure et coucher du soleil, score et rang, boussole avec orages et tornades, radar 160 km, vitesse, état du véhicule, marqueurs à l'écran, alertes, viseur avec estimation des points en direct. L'écran de fin liste les meilleures photos. Les photos (sans interface) sont dans `Saved/Screenshots/<plateforme>/AerosChase/`.

| Touche | Action |
|---|---|
| **Z / S** (ou flèches) | accélérer / freiner, marche arrière |
| **Q / D** | tourner |
| Souris | regarder autour |
| Clic droit (maintenu) | zoom ×4 (viseur) |
| Clic gauche ou **Espace** | photo |
| **T** | trajet rapide : à ≈ 4 km de la tornade la plus proche (sinon de la supercellule), hors de la pluie ; l'horloge avance de 10 min |
| **Échap** ou **P** | Mettre en pause et libérer la souris. Réappuyer pour reprendre la conduite. En pause, **Entrée** termine la journée. |
| **Retour arrière** | menu |

Pas de touches de fonction (F1-F12) dans la démo jouable : elles servent souvent au débogage du moteur.

Options de test : `-AerosChase` (saute le menu), `-AerosChaseAuto` (pilote automatique : va vers les tornades, vise, photographie toutes les 6 s), `-AerosChaseShots=N` (capture avec interface toutes les N s, `AerosChase/auto_###.png`), `-AerosChaseEndAfter=S` (fin de journée après S s de conduite), `-AerosChaseQuitAfter=S`, `-AerosChaseFromMenu=S` (passe par le menu : Entrée après S s), `-AerosChaseNear=km` (distance gardée aux tornades par le pilote, 3 km). Le log écrit aussi la bulle, le briefing et le départ (`Aeros chase: …`). Le log écrit `Aeros chase: day over, score …`.

### Touches de la démo technique (clavier AZERTY)

| Touche | Action |
|---|---|
| Souris, **Z Q S D** (ou flèches) | se déplacer ; **Espace / E** monter, **A / C** descendre ; Shift ×10, Ctrl ×100 |
| **& é " ' ( - è _ ç à** | scénarios : Climat, Beau temps, Orages d'été, Supercellules, Tempête de neige, Saison tropicale, Pluie frontale, **Blizzard**, **Désert / tempêtes de sable**, **Mousson / inondations** |
| B / T / H | bulle chaude (orage) / tornade / ouragan (avec onde de tempête sur la côte) |
| **G** | séisme M6.6 à 15 km |
| **Y** | séisme sous-marin M9 au large → **tsunami** |
| **U** | éruption du volcan (VEI 3, 4, 5, 6, 2…) |
| **O** | déluge de 250 mm → **crue éclair** |
| **L** | rafale descendante → **haboob** sur sol sec |
| **W** | **météo réelle** : Paris, Oklahoma City, Miami, Tokyo, Reykjavik, Phoenix, Mumbai, Montréal, Dakar, Sydney |
| F / V / I | aller à l'orage le plus proche / au volcan / sur la côte face à la mer |
| = / ) (ou pavé + / −, PgUp / PgDn) | vitesse du temps ×2 / ÷2 ; P pause |
| N / M, J / K | −/+ 1 heure, −/+ 1 mois |
| R | radar : réflectivité / vitesse / type de précipitation / **risques** (crue, sable, cendre, tsunami) |
| X | debug 3D (zones d'orage, flèches de vent) |
| **Échap** | Ouvrir le menu de pause et libérer la souris. La navigation se fait au clavier. Reprendre restaure le mode de souris précédent. |
| F1 / Tab | affichage : **simple** → expert → radar seul → caché → aide |
| **F2** | **visite guidée** : 11 étapes (orage, éclairs de nuit, tornade, volcan, séisme, tsunami, crue, haboob, blizzard), chacune expliquée à l'écran |

Les chiffres QWERTY (1-0) marchent aussi pour les scénarios.

### Comprendre ce qui se passe

* **HUD simple** (par défaut) : la météo ici en mots simples, une rose des vents relative à la caméra, un paragraphe « ce qui se passe » qui explique la physique en cours, et des jauges de risque (orage, grêle, tornade, vent, inondation, visibilité, neige, secousse).
* **Marqueurs** : un losange au-dessus de chaque orage, tornade, ouragan, volcan et épicentre, avec type et distance. Hors de l'écran, une flèche au bord donne la direction.
* **Journal d'événements** (en bas à droite) : formation d'orage, tornade, séisme, tsunami, éruption, changement de temps ici.
* **HUD expert** : tous les chiffres (sondage, CAPE, SRH, STP…).
* **Visite guidée** (F2) : chaque étape place la caméra, déclenche le phénomène, l'explique et enregistre une capture dans `Saved/Screenshots/<plateforme>/AerosTour/`. En ligne de commande : `-AerosTour` (ou `-AerosTourQuit` pour quitter à la fin, utile pour des captures automatiques) ; `-AerosTourOnly=1,2,3` ne joue que ces étapes ; `-AerosTornadoShape=0..7` impose la forme des tornades (corde, aiguille, cône, cylindre, concave, sablier, wedge, multi-vortex) et `-AerosTornadoAge=0.4` les fait démarrer à 40 % de leur vie ; `-AerosDumpMaps` enregistre aussi les cartes nuages en PNG (`Saved/AerosDebug`). La visite (et la météo) se met en pause tant que des shaders compilent. L'étape « éclairs » prend sa capture au moment où un éclair brille.

Un seul orage (gameplay) : `UAerosWeatherSubsystem::SetConvectionControl(NaturalInitiation, bClearExisting)` (0 = les orages ne naissent plus que des bulles chaudes `InjectThermalBubble` ; commande répliquée, test `Aeros.Simulation.SingleStorm`).

Console : `aeros.Scenario 0-10`, `aeros.TimeScale X`, `aeros.Time jour heure`, `aeros.Quake M km`, `aeros.Tsunami M`, `aeros.Flood mm`, `aeros.Haboob`, `aeros.Eruption VEI`, `aeros.Live lat lon nom`, `aeros.Bubble`, `aeros.Hurricane`, `aeros.Tornado`, `aeros.Debug 0-2`, `stat Aeros`.

---

## Catastrophes naturelles

| Type | Comment c'est simulé | Gameplay |
|---|---|---|
| **Crues, inondations** | relief tracé sous la grille (line traces), infiltration selon l'humidité du sol (sol gelé ou désert = ruissellement), ruissellement de saturation, routage de Manning vers l'aval, fonte des neiges | plan d'eau autour du joueur (`UAerosWaterSurfaceComponent`), courant qui pousse objets et personnages, flottabilité, dégâts si eau profonde et rapide |
| **Tsunamis** | soulèvement du fond selon Mw, propagation en eau peu profonde (vitesse √(g·h), bathymétrie plateau → abysses), absorption aux bords, déferlement sur la côte | séisme sous-marin M ≥ 7 peu profond → tsunami automatique ; montée de la mer puis retrait ; alerte HUD |
| **Onde de tempête** | même solveur : baromètre inverse (1 cm/hPa) + tension du vent des ouragans | inondation côtière quand un ouragan arrive |
| **Séismes** | Mw, profondeur, loi d'atténuation (PGA), ondes P (6 km/s) puis S (3,5 km/s), durée selon la magnitude, répliques (Bath / Omori), sismicité spontanée (Gutenberg-Richter) | secousse caméra, objets physiques secoués, fractures Chaos, chutes ; intensité de Mercalli au HUD |
| **Volcans** | `AAerosVolcano` : repos → agitation (essaim de séismes) → éruption → déclin ; VEI 1-7, débit ~10^(VEI+2,5) kg/s, colonne de Mastin ; cendres dans la simulation (transport par le vent d'altitude, retombées, ciel assombri), éclairs volcaniques, pyro-convection | coulées de lave qui suivent le vrai relief et brûlent, bombes volcaniques (dégâts + Chaos), nuées ardentes (VEI ≥ 4), cendre au sol |
| **Blizzard** | manteau neigeux initial dans les climats froids, neige soufflée (vent > 9 m/s), voile blanc, refroidissement éolien | visibilité < 400 m, particules de neige au ras du sol, brouillard blanc |
| **Tempêtes de sable** | soulèvement si vent > seuil (dépend de l'humidité), flux ~ (u − u*)²·u, régions désertiques, dépôt, lessivage par la pluie ; les fronts de rafales d'orages créent des haboobs | visibilité réduite, ciel ocre, soleil voilé, particules de sable |

Réglages : `FAerosSimulationSettings` (régions désertiques, zones sismiques, niveau de la mer `SeaLevelZ`, échantillonnage du relief) et *Project Settings → Plugins → Aeros Weather* (Niagara, sons, sismicité spontanée, force de la secousse caméra).

## Météo réelle (bonus)

`UAerosWeatherSubsystem::RequestRealWeather(Latitude, Longitude, Nom)` (ou touche **W**, ou `aeros.Live 48.85 2.35 Paris`) :

1. interroge **Open-Meteo** (gratuit, sans clé) : surface (température, point de rosée, pression, vent, nuages, précipitations, code météo OMM, CAPE, humidité du sol), niveaux 850 et 500 hPa, et la température de la mer (API marine) ;
2. convertit tout en état synoptique de la simulation, règle la latitude et l'heure locale du lieu, passe le temps en ×1 ;
3. amorce ce qui se passe déjà (pluie en cours, orages signalés) ;
4. se met à jour toutes les 15 minutes (réglable).

Ensuite la physique prend le relais : fronts, orages et nuages évoluent à partir de l'état réel. Les coordonnées envoyées à Open-Meteo sont seulement celles du lieu choisi. *Non testé ici : le réseau de mon environnement bloque l'accès à Open-Meteo.*

---

## Architecture (fidèle au cahier des charges)

```
UAerosWeatherSubsystem (UTickableWorldSubsystem)   <-- cerveau, point d'accès global
 ├─ FAerosSimulationThread (FRunnable)            <-- thread dédié, file de commandes lock-free
 │    └─ FAerosSimulation                          <-- grille 2.5D, physique (C++ pur)
 │         └─ snapshot immuable publié (TSharedPtr, pool, 0 copie côté jeu)
 ├─ UAerosStormManager                             <-- tempêtes -> acteurs (LOD), tornades, foudre
 │    ├─ AAerosStormSystem   (répliqué 1 Hz, grêle -> ApplyRadialDamage + Chaos)
 │    ├─ AAerosTornado       (vortex de Rankine, forces physiques, Chaos, débris)
 │    └─ AAerosHurricane     (vortex de Holland dans la simulation)
 ├─ UAerosHazardManager                            <-- séismes, physique des crues, volcans
 │    ├─ AAerosEarthquake    (répliqué, ondes P/S, secousse caméra, Chaos, répliques)
 │    └─ AAerosVolcano       (placé dans le niveau : cendres, lave, bombes, nuées ardentes)
 ├─ UAerosLiveWeather                              <-- météo réelle (Open-Meteo, HTTP + JSON)
 └─ UAerosCloudManager                             <-- textures GPU + Material Parameter Collection
FAerosCloudViewExtension (module AerosCloudRender) <-- rendu maison des nuages (passe avant DOF, r.AerosClouds 1)
AAerosWeatherController   (dans le niveau : réglages, soleil, brouillard, matériau nuages)
AAerosWeatherRadar        (radar Doppler rotatif -> texture UI)
UAerosPrecipitationComponent (pluie/neige/grêle/sable/cendre locales : Niagara ou rendu instancié de secours)
UAerosWaterSurfaceComponent  (plan d'eau des crues, tsunamis, ondes de tempête autour du joueur)
AAerosWeatherNetState     (réseau : seed + horloge + commandes datées)
```

| Classe | Rôle |
|---|---|
| `FAerosSimulation` | grille 2.5D : 3 niveaux par colonne (surface, 850 hPa, 500 hPa) + sol |
| `UAerosWeatherSubsystem` | démarre/arrête, horloge, requêtes (`GetWeatherAtLocation`), événements |
| `UAerosStormManager` | détection → acteurs, genèse des tornades (tirage déterministe), foudre |
| `UAerosCloudManager` | `WeatherMap` / `SurfaceMap` (une texel par cellule) + MPC |
| `AAerosStormSystem` | macro-état répliqué, dégâts de grêle > 30 mm (Chaos + dégâts radiaux) |
| `AAerosTornado` | vent, aspiration des objets physiques, dégâts, fractures Chaos ; entonnoir déformable (tube procédural) : formes corde, aiguille, cône, cylindre, concave, sablier, wedge, multi-vortex choisies selon l'EF ; cycle de vie (descente, maturité, « rope out ») ; inclinaison et ondulation ; stries qui tournent à la vitesse du vortex |
| `AAerosWeatherRadar` | dBZ → couleurs NWS, magenta = grêle / tornade |

## Physique simulée

* **Dynamique** : advection semi-lagrangienne (cubique monotone pour les cellules orageuses), ajustement de pression type eau peu profonde, Coriolis, friction, courants de densité séparés (fronts de rafales, brises).
* **Thermodynamique** : bilan d'énergie au sol (soleil astronomique selon latitude/jour/heure, albédo neige/eau, rayonnement IR, flux sensible et latent), couche limite, montée de parcelle réelle (adiabatique sèche puis pseudo-adiabatique) → **CAPE, CIN, LCL, LFC, EL, isotherme 0 °C, Lifted Index**.
* **Cisaillement** : hodographe 3 niveaux → **SRH 0-1/0-3 km**, cisaillement 0-6 km, mouvement de Bunkers, **STP, SCP, SHIP**.
* **Convection** : déclenchement par convergence, thermiques et soulèvement méso-échelle (bruit déterministe), croissance/dissipation, poches froides, mésocyclones, subsidence compensatoire.
* **Types de nuages** (`Core/AerosCloudTypes.h`, C++ pur, testé) : chaque case porte trois couches, chacune avec son genre (OMM), formé seulement dans ses conditions et à son altitude. **Bas** (< 2 km) : cumulus (couche limite chauffée par le soleil ; humilis / mediocris / congestus selon la flottabilité), stratus (couche saturée et stable près du sol, avec un peu de vent ; sans vent, du brouillard), stratocumulus (couche humide sous une inversion, air sec au-dessus), nimbostratus (pluie continue sans convection). **Moyen** (2-7 km) : altostratus (soulèvement de grande échelle, air humide : nappe épaisse qui s'abaisse en s'humidifiant), altocumulus (humidité moyenne, gradient de température fort en altitude). **Haut** (base vers -38 °C, 6-11 km) : cirrus, cirrostratus (sous un soulèvement, loin devant un front), cirrocumulus (couche instable), sur une humidité de haute troposphère (`UpperRH`) transportée par le vent de 500 hPa, nourrie par les fronts et les enclumes. Cumulonimbus : les orages. Le rendu lit deux cartes de couches (`LayerMapA` / `B`) en plus de la carte météo. `FAerosWeatherSample` donne `LowCloud` / `MidCloud` / `HighCloud`, leurs couvertures et l'espèce des cumulus. Options de test : `-AerosStartScenario=N -AerosStartDay=J -AerosStartHour=H` (démarrer dans une autre masse d'air), `-AerosTourScenario=`, `-AerosTourHour=`, `-AerosTourLookAlt=km` (étape 1), `-AerosTourSettle=S` (les S dernières secondes de l'étape 1 à `-AerosTourTimeScale`, pour photographier à x1 des nuages nés à x600). Le HUD de la démo technique donne l'altitude de la caméra (au-dessus de la mer et du sol).
* **Vie d'un orage** (`FAerosStormData`, testé) : stade `Developing` (la tour monte, pas encore d'enclume), `Mature`, `Dissipating` (le courant ascendant lissé tombe sous 60 % de son meilleur). L'enclume (`Anvil` 0-1, `AnvilTop`) se construit en ~15 min quand le sommet approche la tropopause, **survit à l'orage** et se dissout en ~25 min : un orage mort reste dans la liste (`NumCells == 0`, `IsActive()` faux) tant que son enclume se voit. `GetStorms()` ne rend que les orages actifs (`GetStorms(true)` : enclumes mortes comprises, pour la grille des nuages).
* **Supercellules variées** (Keraunos) : la charge en pluie (`PrecipLoad`, rapport de mélange, base, humidité à 850 hPa, lissée) donne le type (`SupercellType`) : **LP** (air sec, base haute : petit cœur loin à l'avant gauche, peu de pluie, tour striée bien visible), **classique** (cœur à l'avant gauche, crochet de pluie qui contourne le mésocyclone par l'arrière, entrée d'air sèche à l'avant droit), **HP** (très humide : gros cœur sombre, la pluie fait presque le tour du mésocyclone, tornades cachées), **LT** (sommet < 10 km : tout plus petit). Le type peut changer avec la vie de l'orage (classique qui devient HP). Dans l'hémisphère sud tout est en miroir. Pas encore : orages qui se scindent (moteur droit / gauche).
* **Microphysique** : condensation, autoconversion (Kessler), chute, évaporation sous la base, type de précipitation (pluie, neige, grésil, pluie verglaçante, grêle).
* **Grêle** (roadmap) : vitesse terminale `Vt = 9·D^0.8` → plus gros grêlon soutenu par l'updraft `W ≈ 0.5·√(2·CAPE)`, fonte sous l'isotherme 0 °C.
* **Foudre** : taux de Price & Rind selon le sommet du nuage, impacts tirés de façon déterministe. Chaque impact part à son heure simulée exacte (pas en rafale par pas de calcul). Rendu procédural (`AAerosLightningFlash`) : canal fractal (déplacement du point milieu) avec branches récursives ; **négatif nuage-sol** (~90 % : traceur par bonds, 1 à 8 arcs en retour espacés de 40-120 ms, parfois courant continu), **positif** (~10 % : part de l'enclume à 6-15 km du cœur, un arc très puissant, long courant continu), **intra-nuage** (lueur dans le nuage, parfois « rampant » horizontal sous l'enclume). Luminosité, épaisseur et lumière suivent le courant de crête ; le nuage ne s'illumine qu'autour de l'éclair.
* **Ouragans** : genèse (SST > 26,5 °C, faible cisaillement, humidité), intensité potentielle selon la SST, déclin sur terre, bandes spirales, œil.
* **Accumulation** : humidité du sol (flaques), neige (cm), grêle au sol, fonte.

Performances mesurées (cœur seul, 1 thread, 128×128 cellules) : ~35 ms par pas de 30 s simulées. Avec `ParallelFor` (UE) le coût est divisé par le nombre de cœurs. À ×60 il faut 2 pas par seconde.

## Utilisation en C++ / Blueprint

```cpp
UAerosWeatherSubsystem* Weather = UAerosWeatherSubsystem::Get(this);
const FAerosWeatherSample W = Weather->GetWeatherAtLocation(GetActorLocation());
if (W.HailDiameter > 25.f) { /* se mettre à l'abri */ }
Weather->OnLightningStrike.AddDynamic(this, &AMyActor::HandleLightning);
Weather->SetScenario(EAerosScenario::WinterStorm);
```

Blueprint : `Get Aeros Weather`, `Get Weather At`, `Describe Weather`, événements `On Storm Formed`, `On Tornado Touchdown`, `On Lightning Strike`, `On Phenomenon Changed`.

### Brancher vos assets (Project Settings → Plugins → Aeros Weather)

* Niagara `RainSystem`, `SnowSystem`, `HailSystem` : paramètres utilisateur `Intensity` (float), `Wind` (vector m/s), `HailSize` (mm).
* `StormSystem` : `SpawnRate` (= intensité × 1000, comme la roadmap), `Intensity`, `HailSize`, `Mesocyclone`.
* `TornadoSystem` : `Strength`, `CoreRadius`, `MaxWind`. `LightningSystem` : `Start`, `End`.
* Les sons configurés pour la pluie, les impacts de grêle, le tonnerre, les tornades et le vent restent prioritaires. Si la pluie ou le tonnerre n’a pas de fichier audio, `bProceduralWeatherAudio` active la synthèse correspondante par défaut.
* Le tonnerre part du tracé de l’éclair. Le délai associe l’instant du premier retour au trajet à 343 m/s, indépendamment de la vitesse de simulation météo. La position de l’auditeur est suivie jusqu’à 120 ms avant l’arrivée, puis la synthèse démarre sur un thread de travail. Les différentes portions du canal alimentent le grondement sur une fenêtre de 8 s. Le mixage limite la synthèse à six voix simultanées. Deux requêtes de collision statique par décharge permettent d’atténuer les aigus derrière un obstacle et d’estimer une première réflexion sur le plan du sol local. Les échos tardifs sont synthétiques.
* Pour écouter les exemples, compiler `Tests/Standalone/thunder.cpp` en C++20 et passer un dossier de sortie existant en argument. Les WAV à 450 m et à 5 km commencent à la première arrivée sonore.
* Le contrôleur transmet le vent près de la caméra aux feuillages compatibles avec le vent directionnel Unreal, dont SpeedTree. Désactiver `bDriveFoliageWind` si la scène possède déjà sa propre source. Les matériaux génériques peuvent lire `AerosWind` dans la collection météo.
* Le sol de démonstration utilise la saturation de la surface et le bruit du terrain pour réduire la rugosité dans les flaques. Le ruissellement est calculé sur la grille hydrologique. Les rebonds de grêle du rendu de secours utilisent la hauteur du sol sous la caméra.
* En cas de séparation, la nouvelle cellule peut hériter d’une partie de l’enclume du parent. En cas de fusion, une cellule absorbée dans le cœur d’une plus grande transmet son enclume. Ces événements sont estimés à partir des centres et rayons suivis.

### Espèces et prévisualisation

Le HUD de la démo et les champs Blueprint `LowSpecies`, `MidSpecies` et `HighSpecies` de `FAerosWeatherSample` indiquent l'espèce dominante de chaque étage. `CumulusSpecies` reste disponible pour les intégrations existantes. Les noms suivent le [tableau des espèces de l’OMM](https://cloudatlas.wmo.int/en/clouds-species-and-genera-most-frequently-occur-table.html). Le choix des formes utilise des approximations propres à Aeros.

| Couche | Diagnostic et forme |
| --- | --- |
| Altocumulus | Le vent à 500 hPa projeté sur la pente favorise les lentilles stationnaires en air stable. Une couche instable produit des tourelles sur un banc continu ou des flocons isolés selon sa couverture. |
| Cirrus | Le cisaillement sur 6 km accentue les crochets. Une forte couverture épaissit les amas de glace. |
| Cirrostratus et stratus | Les voiles élevés deviennent fibreux avec le cisaillement. Les nappes basses peu couvertes se déchirent. |
| Cumulus et cumulonimbus | La profondeur distingue humilis, mediocris et congestus, puis calvus et capillatus pour les cumulonimbus. La transition du rendu vers la glace dépend aussi de l’altitude. |
| Enclume | Les poches pendantes de mamma, souvent appelées mammatus, se forment sous l’enclume. Elles peuvent accompagner un autre profil. |

`SpeciesMap` transporte quatre poids continus sur la grille météo. Les transitions se font par interpolation entre les cases et les instantanés. Les détails des tours montent plus vite que ceux des petits cumulus. La pause de la simulation arrête cette évolution.

Dans la console de la démo, saisir par exemple `r.AerosClouds.Preview 2` pour examiner les tourelles. Le mode de prévisualisation agit sur le tracé volumétrique et ses ombres. La simulation, les indications du HUD et les autres effets météo continuent normalement.

| Valeur de `r.AerosClouds.Preview` | Profil |
| --- | --- |
| 0 | Simulation normale, valeur par défaut |
| 1 | Altocumulus lenticularis |
| 2 | Altocumulus castellanus |
| 3 | Altocumulus floccus |
| 4 | Cirrus fibratus |
| 5 | Cirrus uncinus |
| 6 | Cirrus spissatus |
| 7 | Cumulus |
| 8 | Mamma sous une enclume à 12,4 km |
| 9 | Stratus |
| 10 | Stratocumulus |
| 11 | Nimbostratus |
| 12 | Cirrostratus |
| 13 | Cirrocumulus |

Pour comparer les profils sur une même machine, ajouter `-AerosTourQuit -AerosCloudGallery -ExecCmds=ShowHUD -AerosTourExec=profilegpu` au lancement de la démo technique. Les captures `Cloud_01.png` à `Cloud_13.png` se trouvent dans `Saved/Screenshots/WindowsEditor/AerosTour`. Pour limiter la visite aux lenticulaires et aux castellanus, ajouter `-AerosTourOnly=1,2`. Le profilage donne une mesure ponctuelle par image dans le journal Unreal.

Les lentilles restent au-dessus du relief tandis que les stries dérivent. Les cellules de l'étage moyen reçoivent un éclairage modulé par leur relief. Pour la glace peu opaque, le rendu estime la lumière transmise à partir de la densité locale. Les tours orageuses et les cumulus conservent le tracé complet vers le soleil.

### Rendu des nuages (module `AerosCloudRender`, `r.AerosClouds 1` par défaut)

Le `VolumetricCloud` du moteur reprojette son historique avec le seul mouvement de la caméra : le vent, l'évolution des nuages et les éclairs le faisaient scintiller (« dither »). Le plugin trace donc ses nuages lui-même, dans une extension de vue (`FAerosCloudViewExtension`, passe `BeforeDOF`, shaders dans `Shaders/Private/AerosClouds.usf` et `AerosCloudDensity.ush`). Le `VolumetricCloud` est caché tant que `r.AerosClouds` vaut 1 ; à 0 on retrouve l'ancien chemin et son matériau.

* **Nuages bas** — Les cumulus se développent en tourelles décalées sur une base commune. Les stratocumulus forment des rouleaux discontinus. La pluie renforce l'opacité des nappes de stratus et de nimbostratus.
* **Étages moyen et supérieur** — Les altocumulus forment des rangées de cellules arrondies, les altostratus une nappe ondulée. Les cirrus suivent le vent d'altitude avec des filaments courbes. Les cirrostratus forment un voile et les cirrocumulus de petits amas. Chaque étage reçoit sa propre modulation de lumière ambiante.
* **Orages** — Le bruit 3D déforme les bords des tours de la grille voxel et étire les cristaux de l'enclume dans la direction du vent d'altitude. Les textures de bruit sont générées au démarrage par `AerosCloudNoise`. Chaque octave de détail rejoint progressivement sa moyenne avec la distance.
* **Tracé** — Le moteur trace un pixel sur quatre à chaque image (un sur seize en qualité 0). Le pas varie de 34 m près de la caméra à 500 m au loin et double dans l'air vide. Le rayon s'arrête quand la transmittance passe sous 1 %.
* **Lumière** — Le tracé vers le soleil couvre 2,6 km. En qualité 2, six échantillons près de la caméra et cinq au loin permettent de distinguer les replis des tours. Le premier segment est le plus court pour préserver les liserés éclairés. Deux échantillons vers le haut modulent la lumière du ciel. La pluie assombrit les nuages et la perspective aérienne du moteur voile les reliefs lointains.
* **Netteté en mouvement** — Le moteur reprojette l'image précédente en pleine résolution avec une interpolation de Catmull-Rom. Il compare le déplacement des orages à la dérive du vent pour choisir la meilleure correspondance. Après accumulation, un filtre renforce le contraste local dans les limites des valeurs voisines. Le résultat filtré ne revient pas dans l'historique.
* **Éclairs** : jusqu'à 8 (`Aeros::TFlashList`, les plus brillants), ajoutés à chaque image sans passer par l'historique ; échelle physique plafonnée (discrets de jour, lumineux la nuit, pas de ciel blanchi).
* **Ombres au sol** : carte 512² de transmittance sur 100 km autour de la caméra (recalée par pas de 1 km, un quart des lignes par image), lue par la fonction de lumière `M_AerosCloudShadow` du soleil ; la sky light baisse sous un ciel couvert.
* **Coût** — L'ancienne mesure de 3,1 à 3,7 ms sur RTX 4060 à 1336×751 en `Quality 2` précède la refonte des formes et le second échantillon d'éclairage ambiant. Utiliser `profilegpu` pour mesurer le rendu actuel.

| Variable | Rôle |
|---|---|
| `r.AerosClouds` | 1 rendu maison (défaut), 0 ancien `VolumetricCloud` |
| `r.AerosClouds.Quality` | De 0 à 3, avec 96 / 128 / 192 / 256 pas maximum et 3 / 4 / 6 / 8 échantillons de soleil. Le tracé répartit les pixels sur des blocs de 4×4, 3×3, 2×2 ou 2×2 selon le niveau. Le niveau 2 est actif par défaut et adapte les blocs en présence d’orages. |
| `r.AerosClouds.StormScale` | Au niveau 2, en présence d’un orage ou d’une tornade hors prévisualisation, 0 sélectionne automatiquement des blocs de 3×3, ou 4×4 à partir de ×30. Régler à 2, 3 ou 4 pour forcer une taille. Le mode 4×4 réduit aussi le nombre de pas au loin et peut adoucir les détails en mouvement. |
| `r.AerosClouds.HistoryBlend` | poids de l'image neuve dans l'accumulation (0,1) |
| `r.AerosClouds.Ambient`, `r.AerosClouds.Haze` | échelle du ciel et de la perspective aérienne (1 = physique) |
| `r.AerosClouds.Flash` | > 0 : éclairs de test près de la caméra ; < 0 : aucun éclair (mesures) |
| `r.AerosClouds.Wind` | test : mouvement imposé pour la reprojection (m/s vers +X) |
| `r.AerosClouds.LogResets` | 1 : journalise chaque remise à zéro de l'historique |

Mesures dans la visite : `-AerosFlickerShots` (paire à 0,2 s), `-AerosFlickerOnSwap` (paire au moment d'un échange de grille voxel), `-AerosTourStepSeconds=N` (étapes après la première), `-AerosTourExec=profilegpu` (temps GPU dans le log à chaque capture), `-AerosTourMove=V` / `-AerosTourYaw=D` (caméra qui avance de côté en m/s et tourne en °/s pendant les étapes après la première : flou et ondulation en mouvement). Script de mesure : `Tests/Visual/flicker.py`.

### Rendu des orages

Le rendu volumétrique utilise la pluie évaporée sous la base pour dessiner les traînées de virga. L’humidité, le relief et le diamètre des grêlons au sol modulent les rideaux de précipitations. Leur couleur et leur opacité restent des approximations visuelles. Les mesures de pluie et de grêle du jeu restent celles de la simulation.

Sur une supercellule, observer la partie haute de la tour pour voir le sommet pénétrant lors des fortes ascendances. Les filaments de glace suivent le vent en altitude. La pluie renforce les filaments visibles au bord de l’entonnoir. Les vortex secondaires apparaissent sur la forme multivortex.

Le canal procédural des éclairs se développe en trois dimensions. Le tracé intranuageux privilégie les portions denses de la grille. Les ramifications s’allument puis s’éteignent selon leur temps d’arrivée. La lumière se répartit entre le nuage, le front de décharge et les branches actives, dans la limite globale de huit sources. Le tracé reste une approximation visuelle du phénomène électrique. Un système Niagara personnalisé garde son propre tracé.

### Contrôle du rendu en mouvement

Pour comparer le coût GPU dans la démo, ajouter ces arguments à la commande de lancement Unreal, puis répéter avec `-AerosTourTimeScale=60`.

```text
-game -RenderOffscreen -unattended -nosound -windowed -ForceRes -ResX=1280 -ResY=720 -AerosTourQuit -AerosTourOnly=1,6,4 -AerosTourStrike -AerosTraceAnchors -AerosTornadoShape=7 -AerosTornadoCore=155 -AerosTornadoVmax=85 -AerosTourStepSeconds=6 -AerosTourShotEvery=2 -AerosTornadoCam=2.2,90,400 -AerosTourScale1=205 -AerosTourTimeScale=3 -AerosTourSettle=4 -AerosTourLookAlt=6 -ExecCmds=ShowHUD -AerosTourExec=profilegpu
```

Dans le journal, relever le temps inclusif GPU de `AerosClouds` pour chaque scène. Chaque mesure correspond à une image. Le profil de la scène des éclairs dépend de l’instant du flash. Pour examiner la traversée d’une supercellule, remplacer la sélection par `-AerosTourOnly=1,3` et ajouter `-AerosSupercellCam=0.8,4,5,0 -AerosTourMove=350`.

Les lignes `Aeros attach tornado` donnent les coordonnées horizontales du pied et du sommet en centimètres, le temps de jeu en secondes et la densité de la grille au point d’attache. Le relevé concerne les entonnoirs affichés à moins de 8 km. Pour estimer la vitesse, comparer uniquement les images consécutives du même entonnoir et exclure les changements de caméra. Plusieurs tornades peuvent partager un même identifiant d’orage.

Pour comparer deux passages avec une seule tornade, utiliser `python Tests/Visual/tour_metrics.py avant.log apres.log` depuis le répertoire du plugin. Les vitesses sont exprimées par seconde de jeu à l’écran, donc amplifiées en accéléré. Le script exclut les intervalles supérieurs à 80 ms. La densité mesurée concerne les points affichés et ne détecte pas les disparitions entre deux relevés.

### Tornades dans les nuages (`r.AerosClouds 1`)

Avec le rendu maison, l'entonnoir, le nuage-mur et la poussière font partie du nuage (même lumière, même pluie, rien dessiné par-dessus) ; le tube en maillage ne sert plus qu'avec `r.AerosClouds 0`. La physique ne change pas (vent, objets aspirés, dégâts, EF, trajectoire, son).

* **Vie** (`Aeros::Funnel::LifeWindMs`) : une tornade naît toujours faible. L'entonnoir descend lentement du nuage (10 % de la vie), puis le vent monte **une catégorie EF après l'autre** jusqu'au pic (~6 % de la vie par catégorie : une future EF5 est d'abord EF0, EF1, EF2...), tient jusqu'à 58 %, redescend de la même façon et meurt en corde. `GetEFRating()` est l'EF du moment (`GetPeakEFRating()` celui du pic, `GetEFTrend()` +1 / 0 / -1). L'entonnoir suit : cône étroit quand elle est faible, wedge à son pic. Une tornade qui perd son orage faiblit à partir de là où elle en est (`DecayAgeForWind`), trois fois plus vite. Échelle EF réelle (rafale 3 s) : EF0 29-38 m/s, EF1 38-50, EF2 50-61, EF3 61-74, EF4 74-90, EF5 au-delà (elle était décalée d'une catégorie).
* **Modèle** (`Core/AerosFunnel.h`, C++ pur, testé hors moteur ; le shader reprend les mêmes formules) : vent du tourbillon `v(r) = Vmax · 2(r/rc) / (1 + (r/rc)²)`, baisse de pression `Δp = ρ Vmax² / (1 + (r/rc)²)`. L'air condense là où `K Δp ≥ ρ g (base − h)` : l'entonnoir s'affine vers le bas, descend plus bas avec un tourbillon plus fort ou une base plus basse, et ne touche le sol que si `K Vmax² ≥ g · base`. Son vent suit la circulation (racine de la force de vie, et plus rapide quand le cœur s'amincit) : l'entonnoir descend de la base à la naissance, reste au sol pendant la phase corde, puis remonte et disparaît.
* **Formes** : elles viennent des paramètres (vent, cœur, base, âge) : cône, corde penchée et courbée en fin de vie, wedge plus large que haut (cœur large, base basse), multi-vortex (EF4+, 2 tirages sur 3 : 3 à 5 petits tourbillons qui tournent dans un voile ; ils se fondent en un seul entonnoir pendant la phase corde).
* **Orage qui tourne** (sans tornade, `FAerosCloudStorm`, 4 orages au plus) : nuage-mur en cuvette sous le mésocyclone, qui s'abaisse et s'élargit à mesure que la rotation s'organise, avec des bandes en spirale qui tournent ; stries en tire-bouchon sur la moitié basse de la tour (fortes sur une LP, faibles sur une HP), effacées au-delà de 15-30 km.
* **Autour** : nuage-mur en cuvette sous la base (bord déchiqueté, stries en spirale qui tournent lentement, descente limitée à 30 % de la hauteur de la base), poussière au sol là où le vent dépasse ~30 m/s (embruns au-dessus de la mer).
* **Rendu** — Le moteur affiche les quatre tornades les plus proches avec un fondu d'une seconde. La base suit le niveau de condensation de l'orage, entre 0,3 et 3 km. Deux rotations animent les stries de l'entonnoir et les panaches de poussière. Près du cœur, le pas du tracé varie de 6 à 30 m selon le rayon de condensation, dans la limite de 100 pas fins par rayon. Le masque de la tornade accélère la mise à jour de l'image accumulée.

| Variable / option | Rôle |
|---|---|
| `r.AerosClouds.TornadoK` | calibrage de la condensation, valeur minimale (2 par défaut) : chaque tornade prend au moins le K qui fait toucher le sol à son entonnoir mûr (`Aeros::Funnel::TouchdownK`, 1,3 x le contact). Il pend sous le nuage pendant la naissance et remonte à la fin de la corde. La tornade suit le mésocyclone de son orage (même à x60) |
| `r.AerosClouds.TornadoDebug` | 1 : dessine le volume de chaque tornade en nuage léger |
| `-AerosTornadoCam=Dist,Alt,LookAlt` | cadrage de l'étape tornade (km, m, m ; distance négative = l'autre côté) ; défaut 2 km, 60 m, 250 m |
| `-AerosTornadoVmax=`, `-AerosTornadoCore=`, `-AerosTornadoSubs=`, `-AerosTornadoAge=` | galerie : vent max (m/s), cœur (m), sous-tourbillons, âge (0-1) ; l'étape de la visite démarre à 0,5 (le pic) |
| `-AerosTornadoLCL=` | force la base de l'entonnoir (m) ; attention, elle ne bouge pas la base du nuage visible |
| `-AerosTornadoShape=N` | 0 corde, 1 aiguille, 2 cône, 3 colonne, 4 concave, 5 sablier, 6 coin, 7 multivortex. Le profil suit la condensation et s’amincit en fin de vie. |
| `-AerosTourStrike` | Déclenche un éclair nuage-sol trois secondes après le début de l’étape 4. Le test vise un orage proche, ou un point à 6,5 km devant la caméra en l’absence d’orage. |
| `-AerosTraceAnchors` | Journalise les coordonnées en cm du pied et du sommet des tornades proches, la densité au raccord et les canaux d’éclairs. À réserver aux tests. |
| `-AerosTourShotEvery=N` | une capture toutes les N secondes de l'étape (`<étape>_tNNN.png`) |

### Suivi des orages

Les orages, cyclones et effets liés utilisent les positions interpolées de la météo affichée. Les points de raccord sont vérifiés dans les deux grilles de densité en cours de fondu, avant le bruit fin du shader. Un éclair nuage-sol conserve son point d’impact et les deux extrémités d’un éclair intranuageux suivent le même orage.

Pendant le chargement de la grille ou en cas de perte du parent, le rendu volumétrique peut masquer momentanément un entonnoir. Les effets physiques restent actifs. Un éclair sans point dense peut encore produire une lueur et du tonnerre. Les effets sans parent, notamment la foudre volcanique, conservent leur placement propre.

### Matériaux

* **Nuages voxel (branche `claude/voxel-clouds`)** : `FAerosCloudVolume` (C++ pur, `Core/`) construit une grille 3D de 320 × 320 × 48 voxels (100 × 100 km × 16 km, voxels de 312 m, recentrée par pas de 10 km) autour de la caméra à partir de la simulation : tour inclinée (LCL → EL), sommet qui dépasse, enclume étalée par le vent de 500 hPa (les enclumes qui se recouvrent mélangent leur hauteur de sommet, s'amincissent vers les bords) avec mammatus irréguliers (bruit de valeurs sur les km monde), cœur de précipitations, nuage-mur, ligne de tours de flanc, nuage en plateau, nappes stratiformes. Reconstruite ≈ 1 fois/s sur un thread de travail, envoyée dans deux textures 3D en alternance (fondu), masquée après un saut > 40 km jusqu'à la nouvelle grille. Le matériau la lit (déformée et érodée par le bruit 3D), garde les cumulus procéduraux, repasse en 2D au-delà de 44-50 km ; au-dessus de 9-11,5 km le nuage est de la glace (enclume, haut des tours) : lisse et fibreux (bruit d'érosion étiré 16 × 16 × 1,5 km) au lieu d'être creusé en bulles ; la lecture verticale de la grille est déformée au-dessus de 6-9 km (±0,5 km de houle, ±0,2 km de bosses) pour donner du relief au dessus des enclumes ; les enclumes divergent et se courbent (`FAerosCloudVolume::AnvilBend` : ±10° au départ, ±25° au bout, bruit de 40 km, même règle en 2D et en 3D) ; les bruits de détail sont lus à un mip choisi selon la distance (LOD) ; ombre des nuages sur 15 km avec 2× les échantillons (25 km / 10 échantillons laissait l'enclume d'un blanc plat), éclairage « Volumetric Advanced » (phase double lobe, 2 octaves de diffusion multiple). Coupes de contrôle : `-AerosDumpMaps` → `Saved/AerosDebug/*_vox_*.png`. Coût GPU (`stat unit`, 1336×751) : ≈ 12 ms vu du sol, 17-20 ms au-dessus d'un champ de cumulus ; réglable par `AAerosWeatherController::CloudSampleScale` (1,25 par défaut) ; `bSharpCloudTracing` (faux par défaut : le tracé demi-résolution, mode 1, scintillait même à x1) et `CloudUpsamplingMode` (-1 = réglage du projet). Mesure du scintillement : `-AerosTourTimeScale=1 -AerosFlickerShots` (deux captures à 0,2 s d'écart, `<étape>_b.png`) ; `-AerosCloudMode=N` essaie un autre `r.VolumetricRenderTarget.Mode`. Le matériau évite tout détail sous ~200 m (bruits au mip 2-3 selon la distance), pilote les déformations par des bruits lisses (dont un second échantillon décorrélé à 9 km par tuile), garde un cœur plein, supprime les miettes hors du contour, et fond le champ de cumulus en couverture douce au-delà de 30-70 km.
* Nuages : `UV = (WorldXY − AerosDomain.xy) / AerosDomain.zw + 0.5` dans `AerosWeatherMap` (R couverture, G base 0-5 km, B sommet 0-16 km, A précipitation) et `AerosCloudShapeMap` (R enclume étalée par le vent de 500 hPa, G courant ascendant, B front de rafales / nuage en plateau, A convection). Le nœud HLSL du matériau place un nuage par cellule de 1,1 km avec une probabilité égale à la couverture (cumulus de 0,6-2,5 km d'épaisseur par beau temps, tours là où la colonne est convective). Ce champ ne donne que la couverture : le bruit `T_VolumeNoiseShape128` à 3 km par tuile (mip 1) creuse les tourelles (remap Nubis : au cœur toutes les bulles restent, au bord seulement les plus grosses), puis `T_VolumeNoiseErosion32` (4 km par tuile) érode ; ces bruits n'ont qu'un canal et sont étirés sur 0-1 ; le bruit dérive avec le vent simulé (`AerosNoiseOffset`), au plus x60 (`UAerosCloudManager::MaxNoiseDriftTimeScale`) : à x600 le champ glissait de 9 km/s et la reconstruction temporelle en faisait du grain. Portée de rendu 180 km.
* **Paysage de la démo** (`AAerosDemoTerrain`, module démo) : hauteur déterministe en C++ pur (`AerosDemoTerrainModel.h`, même seed = même relief) : plaines autour du départ (≈ 0,7 m), collines, lacs (creux sous le niveau de la mer), chaînes de montagnes en bruit « ridged » (jusqu'à ≈ 4 km, aucune à moins de 20 km du départ), côte des `WaterRegions` avec plage, plateau continental et baies (les baies ne font qu'avancer la mer dans les terres : la mer de la simulation reste de la mer), dunes dans les `DesertRegions`, socle plat sous le volcan. Rendu : 9 anneaux imbriqués de 128 × 128 mailles (25 m → 6,4 km, 3,2 → 819 km de large) recentrés sur la caméra (le plus fin tous les 200 m), calculés sur un thread de travail puis échangés ensemble ; bords cousus (pas de fissure). Collisions : une section cachée par anneau (WorldStatic), donc les tracés au sol, le pawn, les caisses, les tornades et l'échantillonnage du relief par la simulation voient le même relief (`TerrainHeight` = relief visible, à la cellule de 2 km près). Couleur de sommet : R sable, G roche (pente, altitude), B neige (> 2,5-2,9 km), A herbe sèche ; le matériau y ajoute un bruit en coordonnées monde (7, 61, 530 m) et la météo. Mer : un plan opaque au niveau de la mer (`SeaLevelZ`), qui suit l'anomalie au large (tsunami, onde de tempête) ; le plan translucide du pawn ne sert plus qu'aux crues. Les lacs sont des cellules d'eau pour la simulation (humidité, eau libre), mais `FindNearestOcean` (tsunami, ouragan, touche I) ignore les étendues d'eau de moins de 150 cellules (600 km²). Aperçu sans Unreal : `Tests/Standalone/terrain_preview.cpp` (carte PNG + hauteurs aux points clés). Dans une carte qui a son propre sol, rien ne change (sauf le plan plat du moteur, remplacé).
* MPC `MPC_AerosWeather` : `AerosWetness`, `AerosSnowDepth`, `AerosHailCover`, `AerosRainIntensity`, `AerosSnowIntensity`, `AerosHailIntensity`, `AerosCloudCover`, `AerosTemperature`, `AerosWindSpeed`, `AerosLightningFlash`, `AerosFogDensity`, `AerosFloodDepth`, `AerosDust`, `AerosAshDepth`, `AerosAshFall`, `AerosBlowingSnow`, `AerosShake`, `AerosSeaLevel`, vecteurs `AerosWind`, `AerosDomain`.

## Réseau

La grille n'est **jamais** répliquée (risque n°1 de la roadmap). Serveur et clients exécutent la même simulation déterministe : même seed, mêmes réglages, mêmes commandes datées en temps simulé (`AAerosWeatherNetState`). Un client qui rejoint rattrape le temps en accéléré et rejoue les commandes. Les acteurs de tempête, tornade et ouragan répliquent seulement leur macro-état.

## Coordonnées

Simulation : x = est, y = nord. Unreal : X = est, **−Y = nord**. Toutes les API exposées renvoient des vecteurs monde Unreal (m/s).

## Tests

* `Session Frontend → Automation → Aeros` : thermodynamique, scénario supercellule, déterminisme, catastrophes (crue, tsunami, haboob, cendres, blizzard).
* Sans Unreal : `Tests/Standalone` (`./build.sh` ou `build.bat`) compile le cœur et lance les mêmes tests en quelques minutes, plus les tests des bruits de nuages (tuilables, étendue, canaux décorrélés, déterminisme) et de la liste d'éclairs. Voir `Tests/Standalone/README.md`.

## Sauvegarde et relecture météo en solo

Dans la console Unreal, le nom de la sauvegarde est facultatif. Par défaut, le plugin utilise `AerosWeather`.

| Commande | Fonction |
|---|---|
| `aeros.Weather save Orage1` | Écrit ou remplace la session météo dans SaveGames. |
| `aeros.Weather load Orage1` | Recalcule les étapes enregistrées puis reprend la météo. |
| `aeros.Weather replay Orage1` | Rejoue la météo depuis le début et la met en pause au temps enregistré. `aeros.TimeScale 60` accélère la lecture. |

Les fonctions Blueprint `SaveWeather` et `LoadWeather` utilisent le même mécanisme. La sauvegarde stocke le scénario, la graine, les commandes météo datées et les relevés de terrain. Le coût de reprise dépend de la durée simulée. Les actions personnalisées soumises directement au thread, les acteurs, les dégâts Chaos, la caméra et le son ne sont pas sérialisés. Les événements visuels peuvent différer lors de la relecture.

## Orages, radar et environnement

* Dans la démo technique, R parcourt les six vues du radar. La vitesse radiale utilise une hauteur de faisceau variable. La rotation représente le rotationnel horizontal à 850 hPa et la vue de rafales montre la divergence du vent au sol. Ces diagnostics dépendent de la résolution de la grille.
* La forme, le vent et l’historique des cellules alimentent les indications ligne de grains, ligne en arc et derecho potentiel. La mention de derecho est une estimation interne au jeu. Les courants descendants des deux flancs influencent le vent interrogé localement.
* La grille GPU de 96 × 96 × 48 autour du premier orage sélectionné couvre 18 à 42 km selon la distance de vue. Elle transporte des quantités normalisées d’eau liquide, de glace et de précipitations et estime une vitesse verticale. Le calcul CPU reste la référence du gameplay. Le niveau de qualité 0 coupe cette grille.
* Les arcs et halos, l’irisation, les rayons solaires et la brume sont approximés au moment de la composition de l’image. La pluie près de la caméra déclenche les arcs. Le halo lunaire dépend du second éclairage atmosphérique.
* Une décharge sur un sol chaud et sec peut amorcer un foyer. La fumée est transportée par le vent. La saturation des pentes produit un indice de glissement. Ces champs influencent les cartes et le rendu, sans déplacement du maillage du terrain.
* La carte locale des traces et du ruissellement couvre 20,48 km à 80 m par pixel. Les traces des tornades persistent sur la session dans une limite de 4 096 échantillons. Les chenaux suivent le débit simulé, avec une largeur visuelle approximative. La mer utilise la vitesse du vent pour moduler ses normales.

## Suite (roadmap)

* Étendre la simulation 3D GPU au-delà du premier orage et valider le couplage avec la grille CPU.
* Raffiner le routage des rivières, la propagation du feu entre cellules, les glissements avec déplacement du terrain et les assets Niagara/MetaSounds.
