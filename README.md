# Quest ROS 2 Video

Projet source pour Meta Quest 3S et Ubuntu 22.04 / ROS 2 Humble. L’APK lance un nœud
`rclcpp` avec Cyclone DDS sur le casque. La capture utilise Camera2 et la Passthrough
Camera API. Le casque affiche le retour dans une fenêtre Android 2D de Horizon OS.
Une deuxième image apparaît côte à côte quand elle est publiée.

| Sens | Topic | Type |
|---|---|---|
| Quest → PC | `/quest/camera/left/image_raw/compressed` | `sensor_msgs/msg/CompressedImage` |
| PC → Quest | `/quest/display/left/compressed` | `sensor_msgs/msg/CompressedImage` |
| PC → Quest | `/quest/display/right/compressed` | `sensor_msgs/msg/CompressedImage` |

Les trois topics transportent des JPEG avec QoS **Best Effort**, **Volatile** et
une file d’une image. La caméra gauche publie à 8 i/s par défaut. L’image est
horodatée à la publication sur le casque. La version fournie couvre la vidéo
monoculaire entrante et un affichage mono ou côte à côte.

## Organisation du dépôt

- `quest_app/` contient le code Android/OpenXR et les scripts de compilation.
- `ros_pkg/meta_quest_bridge/` contient le paquet de lancement ROS 2.
- `ros_pkg/tools/` contient les scripts de test Ubuntu.
- L’APK généré se trouve dans `quest_app/out/quest_ros2_video.apk`.

Depuis la racine du dépôt, compile puis lance le paquet ROS 2 :

```bash
source /opt/ros/humble/setup.bash
colcon build --base-paths ros_pkg --packages-select meta_quest_bridge
source install/setup.bash
ros2 launch meta_quest_bridge quest_tracking.launch.py
```

Le script de réorganisation copie l’ancienne clé de signature dans
`quest_app/.build/debug.keystore` si elle est encore disponible. La
compilation Android recrée son cache au nouvel emplacement.


### Compiler Pepper et les paquets du clone dans un workspace séparé

Garde les sources que tu modifies dans le clone Git. Le workspace
`~/pepper_ws` contient les dépendances Pepper/Gazebo dans `src/` et les
artefacts de compilation dans `build/`, `install/` et `log/`.

```text
~/quest_ros2_video/
├── quest_app/
└── ros_pkg/
    ├── meta_quest_bridge/
    └── pepper_quest_sim/

~/pepper_ws/
├── src/
├── build/
├── install/
└── log/
```

Si le paquet `pepper_quest_sim` est encore dans son archive, extrais son
dossier dans `ros_pkg/`, à côté de `meta_quest_bridge`. Adapte
`quest_repo` au chemin réel de ton clone.

```bash
sudo apt install git python3-rosdep python3-colcon-common-extensions \
  ros-humble-gazebo-ros-pkgs ros-humble-rmw-cyclonedds-cpp

quest_repo="$HOME/quest_ros2_video"
mkdir -p "$HOME/pepper_ws/src"
cd "$HOME/pepper_ws"
source /opt/ros/humble/setup.bash

bash "$quest_repo/ros_pkg/pepper_quest_sim/fetch-pepper.sh"
rosdep update
rosdep install --from-paths src "$quest_repo/ros_pkg" \
  --ignore-src --rosdistro humble -y

colcon build --base-paths src "$quest_repo/ros_pkg" \
  --cmake-args -DCMAKE_BUILD_TYPE=Release
source install/setup.bash
```

Si c’est la première utilisation de `rosdep` sur ce PC, exécute
`sudo rosdep init` avant `rosdep update`. Si une ancienne copie de
`pepper_quest_sim` ou de `meta_quest_bridge` est dans `pepper_ws/src`,
retire-la du périmètre de compilation. Chaque nom de paquet doit
n’apparaître qu’une fois parmi les deux dossiers passés à `--base-paths`.

Pour reconstruire après une modification, relance `colcon build` depuis
`~/pepper_ws` avec les mêmes chemins sources. Fais tes modifications et
tes commits dans le clone Git.

### Démarrer Pepper et afficher sa caméra dans le Quest

Sur le Quest, ouvre l’APK en mode OpenXR, avec `Joy`, poses des manettes
et retour vidéo activés. Depuis un terminal avec le workspace sourcé :

```bash
ros2 launch pepper_quest_sim pepper_quest.launch.py
```

Le launch utilise le domaine DDS 63. Il démarre Pepper avec ses deux bras
dans Gazebo Classic 11. Il relaie sa caméra frontale `/camera_top/image_raw`
en JPEG vers `/quest/display/left/compressed`. Les topics image du Quest
ne sont pas utilisés par le paquet Pepper.

Si `meta_quest_bridge` est installé et le Quest connecté par ADB, tu peux
démarrer aussi son APK. Le launch demande alors de couper la capture du
casque :

```bash
ros2 launch pepper_quest_sim pepper_quest.launch.py start_quest:=true
```

| Argument | Défaut | Fonction |
|---|---|---|
| `gui` | `true` | Afficher Gazebo |
| `rviz` | `false` | Afficher RViz |
| `video` | `true` | Envoyer la caméra de Pepper au Quest |
| `teleop` | `true` | Activer le pont des bras |
| `start_quest` | `false` | Démarrer l’APK par ADB |
| `control_mode` | `pose` | Déplacements des manettes, ou `joy` pour les sticks |
| `camera_topic` | `/camera_top/image_raw` | Entrée vidéo depuis Gazebo |
| `display_side` | `left` | Vue de retour `left` ou `right` |
| `video_fps` | `12.0` | Cadence maximale des JPEG |
| `ros_domain_id` | `63` | Domaine DDS |

### Utiliser les bras

Attends que les deux contrôleurs de bras soient actifs et relâche les deux
gâchettes de prise une fois. **Tiens ensuite la gâchette de prise** de la main
gauche ou droite pour activer le bras correspondant.

En mode `pose`, le nœud mémorise la pose de la manette et les angles du bras à
chaque appui. Bouger la manette vers le haut ou latéralement modifie l’épaule,
la déplacer vers l’avant ou l’arrière modifie le coude, et la faire pivoter en
lacet modifie le poignet. Il s’agit d’une correspondance par articulation
dans les axes de la pose reçue. Le bras ne calcule pas une trajectoire
cartésienne de l’effecteur.

En mode `joy`, les axes du stick pilotent l’élévation et l’écartement de
l’épaule. Tu peux ainsi essayer la simulation avec un APK qui publie déjà
les gâchettes et les sticks.

Relâcher la gâchette arrête le mouvement commandé. Une perte des échantillons
et le recentrage d’une manette imposent de relâcher avant de reprendre.
Les angles sont bornés aux limites des articulations de la simulation.

Pour tester au stick si les topics de pose ne sont pas disponibles :

```bash
ros2 launch pepper_quest_sim pepper_quest.launch.py control_mode:=joy
```

Pour vérifier le retour vidéo sans commander les bras, lance avec
`teleop:=false`.

### Vérifier

Dans un second terminal avec le même workspace sourcé :

```bash
cd "$HOME/pepper_ws"
source /opt/ros/humble/setup.bash
source install/setup.bash
export ROS_DOMAIN_ID=63 RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
ros2 control list_controllers
ros2 topic hz /quest/display/left/compressed
ros2 topic echo /quest/controller/right/joy --field axes
```

Le pont utilise `axes[3]` pour la gâchette de prise du Quest. Si les Joy
arrivent mais que le bras reste immobile en mode pose, vérifie aussi
`ros2 topic hz /quest/controller/right/pose`, ou essaie
`control_mode:=joy`. Si l’image reste vide, contrôle d’abord
`ros2 topic hz /camera_top/image_raw`.

## 1. Construire l’APK

Depuis le dossier extrait, sur Ubuntu 22.04 x86-64, dans un terminal sans
workspace ROS sourcé :

```bash
bash quest_app/install-deps.sh
bash quest_app/build-apk.sh
```

Sur Ubuntu 22.04, Lark est fourni par `python3-lark` dans le dépôt
`universe`. Si APT ne le trouve pas, active ce dépôt avec
`sudo add-apt-repository universe` avant de relancer le script.

Le premier script installe les paquets Ubuntu et télécharge SDK, NDK et outils
Android. Il t’invite à accepter les licences Android. Android Studio est facultatif.
Le deuxième récupère l’amont [Sensors for ROS](https://github.com/sloretz/sensors_for_ros)
à un commit précis, importe les sources Humble et compile `rclcpp` et Cyclone DDS
pour ARM64. Les révisions importées sont enregistrées dans
`quest_app/.build/ros-sources.repos`. Garde ce dossier pendant le développement. Le premier
build télécharge plusieurs dépôts et peut être long. Utilise
`JOBS=2 bash quest_app/build-apk.sh` si la compilation manque de mémoire.

Le SDK est installé par défaut dans `~/Android/quest-ros2-sdk`. Pour réutiliser un
autre emplacement, définis `ANDROID_HOME` avant les deux scripts. Le résultat
signé avec une clé de développement locale est `quest_app/out/quest_ros2_video.apk`.

## 2. Connecter le Quest et installer l’APK

1. Sur le Quest 3S, utilise Horizon OS v74 ou plus récent et active le passthrough.
2. Active le **mode développeur** dans l’application mobile Meta Horizon.
3. Branche le Quest directement au PC avec un câble USB de données. Mets le
   casque et accepte **Autoriser le débogage USB**.
4. Vérifie la liaison et installe l’APK depuis le dossier du projet :

```bash
adb devices -l
adb install -r quest_app/out/quest_ros2_video.apk
```

Le Quest doit apparaître avec l’état `device`. Si l’installation affiche
`Performing Streamed Install` puis échoue sans détail, essaie :

```bash
adb install --no-streaming -r quest_app/out/quest_ros2_video.apk
```

Si le message reste vide, demande le résultat directement à Android :

```bash
adb push quest_app/out/quest_ros2_video.apk /data/local/tmp/quest_ros2_video.apk
adb shell pm install -r /data/local/tmp/quest_ros2_video.apk
```

## 3. Lancer l’application sur le domaine ROS 2 63

Le code source livré utilise le domaine 0 quand tu ouvres l’application depuis
la bibliothèque. Pour lancer le domaine **63** avec l’APK déjà installé :

```bash
adb shell am force-stop org.questros.video
adb shell am start -n org.questros.video/.MainActivity --ei ros_domain_id 63
```

Autorise l’accès aux caméras à la première ouverture et garde le casque porté,
l’application au premier plan. Le panneau affiche l’état de la capture. L’USB
sert à l’installation et au lancement ADB. Les images passent sur le réseau
local via DDS.

Pour utiliser le domaine 63 aussi en ouvrant **Quest ROS 2 Video** depuis
**Bibliothèque → Sources inconnues**, remplace la valeur par défaut dans
`quest_app/android/MainActivity.java`, puis reconstruis et réinstalle l’APK :

```java
int domain = getIntent().getIntExtra("ros_domain_id", 63);
```

## 4. Tester la boucle sur Ubuntu

Connecte le Quest et le PC au même réseau local. Si un VPN détourne le trafic
local, utilise le réseau local sans ce tunnel pour le test.

```bash
sudo apt update
sudo apt install ros-humble-rmw-cyclonedds-cpp ros-humble-cv-bridge \
  ros-humble-rqt-image-view python3-opencv

source /opt/ros/humble/setup.bash
export RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
export ROS_DOMAIN_ID=63
export ROS_LOCALHOST_ONLY=0
ros2 daemon stop
python3 ros_pkg/tools/demo_ros2.py --publish-raw
```

La mire animée doit apparaître dans le casque et le terminal doit afficher un
compteur positif d’images reçues toutes les deux secondes, simultanément.
Ajoute `--two-views` pour tester les deux écrans côte à côte. Avec
`--publish-raw`, le script republie aussi la caméra du casque en
`sensor_msgs/msg/Image` sur `/quest/camera/left/image_raw`.

Dans un deuxième terminal configuré avec le même environnement ROS 2 :

```bash
source /opt/ros/humble/setup.bash
export RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
export ROS_DOMAIN_ID=63
export ROS_LOCALHOST_ONLY=0
ros2 topic list -t
ros2 run rqt_image_view rqt_image_view /quest/camera/left/image_raw
```

Pour afficher une image provenant d’un autre nœud, arrête la mire et publie
des JPEG de type `sensor_msgs/msg/CompressedImage` vers un des topics
`/quest/display/` ci-dessus.

## Afficher la webcam du PC dans le Quest

Ouvre **Quest ROS 2 Video** dans le casque. Si tu utilises
`quest_tracking.launch.py`, conserve `display:=true`. Arrête la mire
(`ros_pkg/tools/quest-test.sh video` ou `ros_pkg/tools/demo_ros2.py`) si elle publie encore sur le
topic de retour. Le PC et le Quest doivent utiliser le domaine ROS 2 63
et être joignables sur le réseau local.

Sur Ubuntu, installe les paquets nécessaires :

```bash
sudo apt install ros-humble-usb-cam ros-humble-image-transport \
  ros-humble-compressed-image-transport
```

**Terminal 1 — démarrer la webcam du PC**

```bash
source /opt/ros/humble/setup.bash
export ROS_DOMAIN_ID=63 RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
ros2 run usb_cam usb_cam_node_exe
```

**Terminal 2 — compresser le flux et l’envoyer au Quest**

```bash
source /opt/ros/humble/setup.bash
export ROS_DOMAIN_ID=63 RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
ros2 run image_transport republish raw compressed --ros-args \
  -r in:=/image_raw \
  -r out/compressed:=/quest/display/left/compressed
```

Si le pilote publie sous `/usb_cam/image_raw`, remplace `in:=/image_raw`
par `in:=/usb_cam/image_raw`. La commande `ros2 topic list -t` permet de
repérer le topic brut, de type `sensor_msgs/msg/Image`.

Pour afficher le flux dans la deuxième vue, utilise
`/quest/display/right/compressed` comme destination. Si le casque reste
en attente, vérifie que des JPEG arrivent sur le topic de retour avec
`ros2 topic hz /quest/display/left/compressed`.

## Dépannage

### ADB et USB

- **Liste ADB vide.** Regarde si le Quest apparaît dans `lsusb`. Sinon,
  essaie un autre câble USB de données et branche le casque directement sur
  un port du PC.
- **`unauthorized`.** Remets le casque et accepte la demande de débogage USB.
  Débranche et rebranche le câble si la demande n’apparaît pas.
- **`no permissions` alors que le Quest est visible dans `lsusb`.** Si ton
  utilisateur est déjà dans `plugdev` et que le casque apparaît avec
  l’identifiant constructeur `2833`, ajoute la règle suivante :

```bash
sudo tee /etc/udev/rules.d/99-quest-adb.rules >/dev/null <<'EOF'
SUBSYSTEM=="usb", ENV{DEVTYPE}=="usb_device", ATTR{idVendor}=="2833", GROUP="plugdev", MODE="0660"
EOF
sudo udevadm control --reload-rules
```

Débranche puis rebranche le Quest et relance `adb kill-server` puis
`adb devices -l` sans `sudo`.

### Compilation et ROS 2

**La compilation échoue.** Garde le dossier `quest_app/.build` et relance
`JOBS=1 bash quest_app/build-apk.sh 2>&1 | tee build-apk.log`. Si ton journal mentionne
`ament_cmake_libraries`, `rosidl_adapter`, `rosidl_parser` ou
`rosidl_default_runtime`, vérifie que tu utilises la version corrigée de
`quest_app/build-apk.sh`, qui déclare ces dépendances dans le superbuild.

**`librmw_cyclonedds_cpp.so` introuvable.** Installe
`ros-humble-rmw-cyclonedds-cpp` sur Ubuntu et recharge
`/opt/ros/humble/setup.bash` avant de relancer le script de test.


**Les topics du Quest n’apparaissent pas.** Vérifie le domaine ROS, le
pare-feu, la présence du Quest sur le même LAN et l’isolation Wi-Fi. Tu peux
indiquer l’IPv4 du PC comme pair DDS au casque. Exemple avec l’adresse
`192.168.1.118` :

```bash
adb shell am force-stop org.questros.video
adb shell am start -n org.questros.video/.MainActivity \
  --es dds_peer 192.168.1.118 --ei ros_domain_id 63 --ei camera_fps 8
```

Si le réseau ne transmet pas le multicast, indique également l’IP du Quest
comme pair côté PC avant de redémarrer les nœuds PC. Remplace l’adresse
d’exemple ci-dessous par celle du casque.

```bash
export CYCLONEDDS_URI='<CycloneDDS><Domain><Discovery><Peers><Peer address="192.168.1.111"/></Peers></Discovery></Domain></CycloneDDS>'
ros2 daemon stop
```

**La mire apparaît et le compteur caméra reste à zéro.** Vérifie la permission
et l’état affiché dans l’application. Pour obtenir les erreurs :

```bash
adb logcat -s QuestRosVideo AndroidRuntime
```

L’APK cherche les tags Camera2 Meta de la caméra gauche, puis tente l’ID 50 s’il
est visible. Tu peux choisir un ID de caméra explicitement avec
`--es camera_id ID` dans la commande de démarrage ADB. Ferme l’application
avant de la relancer avec d’autres options.

**L’image se fige.** Essaie d’abord une seule mire et une cadence
`--ei camera_fps 5`. Les topics DDS transportent des JPEG indépendants.

## Structure et vérification

- `quest_app/android/` contient l’activité, la capture Camera2 et l’affichage.
- `quest_app/native/` contient le nœud ROS 2 C++ et l’interface JNI.
- `ros_pkg/tools/demo_ros2.py` teste la publication du retour et la réception de la caméra.
- `quest_app/install-deps.sh` et `quest_app/build-apk.sh` préparent et génèrent l’APK.

La boucle vidéo a été testée sur Quest 3S avec Ubuntu 22.04 et ROS 2 Humble.

Références : [Sensors for ROS](https://github.com/sloretz/sensors_for_ros) et
[Passthrough Camera API](https://developers.meta.com/vr/documentation/native/android/pca-native-overview/).

## Essai des boutons Touch avec des messages Joy

Ce test utilise l’APK de suivi du [fork Oculus Reader pour Quest 3](https://github.com/jborbik/oculus_reader)
et un pont ROS 2 sur Ubuntu. Garde le câble USB branché et ouvre le suivi au
premier plan. Le test vise les manettes et s’effectue séparément de la vidéo.
Le fork décrit la prise en charge du Quest 3 comme bêta. Vérifie le résultat
sur ton Quest 3S.

Une fois le Quest visible dans `adb devices -l` avec l’état `device`, depuis
le dossier `quest_ros2_video` :

```bash
sudo apt install git-lfs
git clone https://github.com/jborbik/oculus_reader.git ../oculus_reader
git -C ../oculus_reader lfs pull
adb install -r -t ../oculus_reader/oculus_reader/APK/teleop-debug.apk
adb shell am start -n com.rail.oculus.teleop/.MainActivity \
  -a android.intent.action.MAIN -c android.intent.category.LAUNCHER
```

Si Android signale un conflit de signature, identifie l’application existante
avant de la remplacer. Le nom de paquet est `com.rail.oculus.teleop`.

Dans un terminal Ubuntu, démarre le pont :

```bash
source /opt/ros/humble/setup.bash
export RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
export ROS_DOMAIN_ID=63
python3 ros_pkg/tools/quest_joy.py
```

Dans un autre terminal configuré avec le même domaine et le même RMW :

```bash
ros2 topic echo /quest/controller/right/joy --field buttons
# Autre terminal ou après Ctrl+C pour la manette gauche :
ros2 topic echo /quest/controller/left/joy --field buttons
```

| Index `buttons` | Gauche | Droite |
|---|---|---|
| 0 | X | A |
| 1 | Y | B |
| 2 | Clic du stick | Clic du stick |
| 3 | Gâchette index | Gâchette index |
| 4 | Gâchette de prise | Gâchette de prise |

`axes` contient X et Y du stick, la gâchette index et la gâchette de prise.
Une valeur `1` dans `buttons` représente un bouton appuyé. Le pont publie
une fois l’état neutre d’une manette lors d’une perte du flux détectée.
