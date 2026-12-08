# Pepper Quest Sim

Paquet ROS 2 Humble pour Ubuntu 22.04. Il lance Pepper dans **Gazebo Classic 11**,
envoie sa caméra RGB frontale au Quest et commande les deux bras simulés.
Le nœud vidéo s’abonne à la caméra de Gazebo. Les images du casque n’entrent
pas dans cette chaîne.

## Installation

Décompresse `pepper_quest_sim` dans le dossier `src` d’un workspace ROS 2.
Depuis la racine du workspace :

```bash
source /opt/ros/humble/setup.bash
sudo apt install git python3-rosdep python3-colcon-common-extensions \
  ros-humble-gazebo-ros-pkgs ros-humble-rmw-cyclonedds-cpp

bash src/pepper_quest_sim/fetch-pepper.sh
rosdep update
rosdep install --from-paths src --ignore-src --rosdistro humble -y
colcon build --cmake-args -DCMAKE_BUILD_TYPE=Release
source install/setup.bash
```

Si `rosdep` est utilisé pour la première fois sur ce PC, initialise-le avec
`sudo rosdep init` avant `rosdep update`. Le script récupère la version
référencée de [Pepper pour Humble](https://github.com/tuncismail/pepper-robot-ros2-gazebo-simulation/tree/b5a67cc55bceff8ff454f824e84cf0da3c00942f)
et applique le correctif Gazebo du projet à `gazebo_ros2_control` 0.4.10.
Les modèles et le correctif restent dans leurs dépôts respectifs.

## Lancement

Sur le Quest, ouvre l’APK en mode OpenXR, avec `Joy`, poses des manettes
et retour vidéo activés. Depuis un terminal avec le workspace sourcé :

```bash
ros2 launch pepper_quest_sim pepper_quest.launch.py
```

Le launch utilise le domaine DDS 63. Il démarre Gazebo avec Pepper et ses bras,
relaie `/CameraTop/image_raw` vers `/quest/display/left/compressed` et
abonne la téléopération aux manettes.

Si `meta_quest_bridge` est installé et le Quest connecté par ADB, tu peux
démarrer aussi son APK. Le launch demande alors de couper la capture du
casque :

```bash
ros2 launch pepper_quest_sim pepper_quest.launch.py start_quest:=true
```

| Argument | Défaut | Fonction |
|---|---|---|
| `gui` | `true` | Afficher Gazebo |
| `sim_speed` | `1.15` | Facteur cible pour la vitesse physique |
| `hands` | `true` | Actionner les doigts avec les gâchettes index |
| `rviz` | `false` | Afficher RViz |
| `video` | `true` | Envoyer la vidéo de Pepper au Quest |
| `bottom_video` | `false` | Afficher les deux vues simultanément |
| `initial_camera` | `top` | Caméra affichée au démarrage en mode une vue |
| `teleop` | `true` | Activer le pont des bras |
| `head_tracking` | `true` | Suivre le casque et viser la main gauche |
| `start_quest` | `false` | Démarrer l’APK par ADB |
| `control_mode` | `pose` | Sticks, ou `pose` pour la correspondance par déplacement |
| `CameraTopic` | `/CameraTop/image_raw` | Entrée vidéo depuis Gazebo |
| `display_side` | `left` | Vue de retour `left` ou `right` |
| `video_fps` | `12.0` | Cadence maximale des JPEG |
| `ros_domain_id` | `63` | Domaine DDS |

Par défaut, le casque affiche une seule vue. Appuie sur **B** sur la
manette droite pour passer du haut au bas ou revenir au haut. Le nœud
détecte le front montant de `buttons[2]` sur `/quest/controller/right/joy`.
En maintenant B, la vue ne change qu’une fois. Pour démarrer sur le bas,
lance avec `initial_camera:=bottom`.

Pour afficher les deux caméras côte à côte, utilise :

```bash
ros2 launch pepper_quest_sim pepper_quest.launch.py bottom_video:=true
```

Avec les réglages par défaut, le haut arrive à gauche et le bas à droite.
La caméra basse utilise `/CameraBottom/image_raw`. Dans ce mode, B est inactif.
L’option `video:=false`
coupe les deux flux.

## Suivi du regard vers la main gauche

Avec la mise à jour des poses locales dans l’APK, le nœud compare
`/quest/head/pose` et `/quest/controller/left/pose_local` dans le repère
commun `quest_local`. Oriente le casque vers ta main gauche tenue devant
toi. Quand elle entre dans le cône de visée, Pepper oriente sa tête vers son
repère TF `l_gripper`. Hors de ce cône, la tête suit l’orientation du casque
par rapport à la première pose reçue. Regarde droit devant au lancement
pour définir cette référence.

La direction est celle du casque. Le test détecte donc un mouvement de la tête.
Les angles restent dans les limites des articulations de Pepper, y compris si
sa main est trop basse pour être visée exactement. Utilise
`head_tracking:=false` pour couper ce nœud.

## Utiliser les bras

Attends que les deux contrôleurs de bras soient actifs et relâche les deux
gâchettes de prise une fois. **Tiens ensuite la gâchette de prise** de la main
gauche ou droite pour activer le bras correspondant.

En mode `pose`, le nœud mémorise la pose de la manette et les angles du bras à
chaque appui. Bouger la manette vers le haut ou latéralement modifie l’épaule,
la déplacer vers l’avant ou l’arrière modifie le coude, et la faire rouler autour
de son axe longitudinal modifie la rotation de la paume. Il s’agit d’une correspondance par articulation
dans les axes de la pose reçue. Le bras ne calcule pas une trajectoire
cartésienne de l’effecteur.

En mode `joy`, les axes du stick pilotent l’élévation et l’écartement de
l’épaule. Tu peux ainsi essayer la simulation avec un APK qui publie déjà
les gâchettes et les sticks.

Relâcher la gâchette arrête le mouvement commandé. Une perte des échantillons
impose de relâcher avant de reprendre. En mode `pose_reference:=reset`,
le recentrage d’une manette impose également de relâcher.
Les angles sont bornés aux limites des articulations de la simulation.

## Régler le sens des bras

En mode pose, `pose_reference:=local` utilise les topics `pose_local` du
dernier APK. Lever la manette est ainsi mesuré selon la verticale du Quest,
même si la main a été recentrée dans une autre orientation. Pour un APK
plus ancien, utilise `pose_reference:=reset` et garde la manette dans une
orientation neutre lors du recentrage.

Les paramètres `left_lift_sign` et `right_lift_sign` inversent le mouvement
vertical du bras correspondant quand ils valent `-1`. Ils agissent aussi
sur l’axe vertical du stick. En mode pose, `left_wrist_sign` et
`right_wrist_sign` inversent la rotation du poignet. Les quatre signes
valent `1` par défaut. Tu peux inverser les deux signes des mouvements
qui posent problème, par exemple :

```bash
ros2 launch pepper_quest_sim pepper_quest.launch.py control_mode:=pose \
  right_wrist_sign:=-1 left_lift_sign:=-1
```

## Cadence de simulation et mains

Par défaut, `sim_speed:=1.15` vise un temps simulé jusqu’à 15 % plus rapide.
Le pas physique du monde Pepper reste à 1 ms. Gazebo peut tourner en
dessous de cette cible si le PC sature. Utilise `gui:=false` pour faire
un essai sans fenêtre Gazebo et `sim_speed:=1.0` pour revenir à la cadence
d’origine.

Chaque gâchette index ferme proportionnellement la main du même côté.
Le relâchement ouvre la main. Le pont lit `axes[2]` sur chaque topic
`Joy` et garde la gâchette de prise pour la commande du bras. Les
contrôleurs des doigts sont ajoutés au modèle de simulation au lancement.
Les doigts reproduisent la fermeture visuelle du modèle Pepper.

```bash
ros2 launch pepper_quest_sim pepper_quest.launch.py control_mode:=pose sim_speed:=1.15
ros2 topic echo /right_hand_controller/commands
```

Installe `ros-humble-position-controllers` si le plugin de contrôle des
mains manque après la mise à jour.

## Vérifier

Dans un second terminal avec le même workspace sourcé :

```bash
export ROS_DOMAIN_ID=63 RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
ros2 control list_controllers
ros2 topic hz /quest/display/left/compressed
ros2 topic echo /quest/controller/right/joy --field axes
```

Le pont utilise `axes[3]` pour la gâchette de prise du Quest. Si les Joy
arrivent mais que le bras reste immobile en mode pose, vérifie aussi
`ros2 topic hz /quest/controller/right/pose`, ou essaie
`control_mode:=joy`. Si l’image reste vide, contrôle d’abord
`ros2 topic hz /CameraTop/image_raw`.
