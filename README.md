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

## 1. Construire l’APK

Depuis le dossier extrait, sur Ubuntu 22.04 x86-64, dans un terminal sans
workspace ROS sourcé :

```bash
./install-deps.sh
./build-apk.sh
```

Sur Ubuntu 22.04, Lark est fourni par `python3-lark` dans le dépôt
`universe`. Si APT ne le trouve pas, active ce dépôt avec
`sudo add-apt-repository universe` avant de relancer le script.

Le premier script installe les paquets Ubuntu et télécharge SDK, NDK et outils
Android. Il t’invite à accepter les licences Android. Android Studio est facultatif.
Le deuxième récupère l’amont [Sensors for ROS](https://github.com/sloretz/sensors_for_ros)
à un commit précis, importe les sources Humble et compile `rclcpp` et Cyclone DDS
pour ARM64. Les révisions importées sont enregistrées dans
`.build/ros-sources.repos`. Garde ce dossier pendant le développement. Le premier
build télécharge plusieurs dépôts et peut être long. Utilise
`JOBS=2 ./build-apk.sh` si la compilation manque de mémoire.

Le SDK est installé par défaut dans `~/Android/quest-ros2-sdk`. Pour réutiliser un
autre emplacement, définis `ANDROID_HOME` avant les deux scripts. Le résultat
signé avec une clé de développement locale est `out/quest_ros2_video.apk`.

## 2. Connecter le Quest et installer l’APK

1. Sur le Quest 3S, utilise Horizon OS v74 ou plus récent et active le passthrough.
2. Active le **mode développeur** dans l’application mobile Meta Horizon.
3. Branche le Quest directement au PC avec un câble USB de données. Mets le
   casque et accepte **Autoriser le débogage USB**.
4. Vérifie la liaison et installe l’APK depuis le dossier du projet :

```bash
adb devices -l
adb install -r out/quest_ros2_video.apk
```

Le Quest doit apparaître avec l’état `device`. Si l’installation affiche
`Performing Streamed Install` puis échoue sans détail, essaie :

```bash
adb install --no-streaming -r out/quest_ros2_video.apk
```

Si le message reste vide, demande le résultat directement à Android :

```bash
adb push out/quest_ros2_video.apk /data/local/tmp/quest_ros2_video.apk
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
`android/MainActivity.java`, puis reconstruis et réinstalle l’APK :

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
python3 demo_ros2.py --publish-raw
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

**La compilation échoue.** Garde le dossier `.build` et relance
`JOBS=1 ./build-apk.sh 2>&1 | tee build-apk.log`. Si ton journal mentionne
`ament_cmake_libraries`, `rosidl_adapter`, `rosidl_parser` ou
`rosidl_default_runtime`, vérifie que tu utilises la version corrigée de
`build-apk.sh`, qui déclare ces dépendances dans le superbuild.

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

- `android/` contient l’activité, la capture Camera2 et l’affichage.
- `native/` contient le nœud ROS 2 C++ et l’interface JNI.
- `demo_ros2.py` teste la publication du retour et la réception de la caméra.
- `install-deps.sh` et `build-apk.sh` préparent et génèrent l’APK.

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
python3 quest_joy.py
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


## Mode immersif et manettes Touch

Le mode immersif affiche le retour vidéo sur un panneau OpenXR et publie les
sticks et les boutons directement en DDS. Il partage la capture et les topics
vidéo avec le mode Android 2D. Le build télécharge le chargeur OpenXR Android
ARM64 depuis Maven Central.

Ferme l’application avant de changer de mode, puis démarre l’activité XR :

```bash
adb shell am force-stop org.questros.video
adb shell am start -n org.questros.video/.XrActivity \
  -a android.intent.action.MAIN \
  -c com.oculus.intent.category.VR --ei ros_domain_id 63
```

Garde le casque porté, l’application au premier plan et les manettes actives.
Si Horizon OS demande l’autorisation des caméras, accepte-la. La lecture des
sticks dans OpenXR reste utilisable même si la permission caméra est refusée.

Dans un terminal Ubuntu :

```bash
source /opt/ros/humble/setup.bash
export RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
export ROS_DOMAIN_ID=63
ros2 topic echo /quest/controller/right/joy
```

Bouge le stick droit, clique dessus, puis appuie sur **A** et **B**. L’autre
topic est `/quest/controller/left/joy`. Chaque message est un
`sensor_msgs/msg/Joy`. Les axes restent dans l’intervalle OpenXR de −1 à +1.

| Champ | Manette gauche | Manette droite |
|---|---|---|
| `axes[0]` | Stick X | Stick X |
| `axes[1]` | Stick Y | Stick Y |
| `buttons[0]` | Clic du stick | Clic du stick |
| `buttons[1]` | X | A |
| `buttons[2]` | Y | B |

Le nœud publie environ 30 messages par seconde par manette active. Il publie
un état neutre quand il détecte la perte de la manette ou du focus OpenXR.
Pour vérifier la vidéo en simultané, lance `python3 demo_ros2.py --publish-raw`
dans un autre terminal configuré sur le même domaine et le même RMW.

Si l’activité se ferme ou que le panneau reste vide :

```bash
adb logcat -s QuestRosXR QuestRosVideo OpenXR-Loader AndroidRuntime
```

Pour revenir à la fenêtre vidéo Android 2D, arrête l’application avec
`adb shell am force-stop org.questros.video` puis lance `.MainActivity`.


## Gâchettes et vitesses des manettes

En mode OpenXR, chaque message Joy ajoute deux axes aux axes existants :

| Axe | Mesure |
|---|---|
| 0 | Stick X, de −1 à +1 |
| 1 | Stick Y, de −1 à +1 |
| 2 | Gâchette index, de 0 à 1 |
| 3 | Gâchette de prise, de 0 à 1 |

Les boutons restent dans le même ordre. Les vitesses des deux manettes sont
publiées en `geometry_msgs/msg/TwistStamped` sur `/quest/controller/left/twist`
et `/quest/controller/right/twist`. Le repère `quest_local` correspond au
repère local OpenXR converti en axes ROS, avec X vers l’avant, Y vers la
gauche et Z vers le haut. Les vitesses linéaires sont en m/s et les vitesses
angulaires en rad/s. Le stamp indique l’heure de publication par le Quest.
Le topic Twist ne produit de mesure que si OpenXR fournit les deux vitesses.
Aucune transformation TF n’est publiée par cette mise à jour.

Avec le domaine 63 et Cyclone DDS déjà configurés sur Ubuntu :

```bash
ros2 topic echo /quest/controller/right/joy --field axes
ros2 topic echo /quest/controller/right/twist
```


## Lancement direct depuis le Quest

Ouvre **Quest ROS 2 Video** dans **Bibliothèque → Sources inconnues**.
L’icône ouvre le mode immersif sur le domaine ROS 2 63. Le PC et le Quest
doivent être sur le même réseau. Le câble USB sert à installer le nouvel APK.

Depuis Ubuntu, pour vérifier les manettes ou la vidéo :

```bash
./quest-test.sh joy right
./quest-test.sh twist left
./quest-test.sh video
```

Lance les tests dans des terminaux séparés si tu veux les faire en parallèle.
