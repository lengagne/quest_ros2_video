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

## 2. Installer sur le casque

Sur le Quest 3S, utilise Horizon OS v74 ou plus récent, active le passthrough
et le mode développeur. Branche le câble USB, accepte le débogage dans le
casque puis lance :

```bash
adb devices
adb install -r out/quest_ros2_video.apk
```

Ouvre **Quest ROS 2 Video** dans les applications installées, en regardant
dans **Sources inconnues** si nécessaire. Autorise l’accès aux caméras du casque.
Garde l’application ouverte pendant le test. Le panneau affiche l’état de capture.

Tu peux aussi ouvrir l’application depuis Ubuntu sur le domaine 0, à 8 i/s :

```bash
adb shell am start -n org.questros.video/.MainActivity
```

Le câble USB sert à installer et diagnostiquer l’application. Les images ROS 2
passent sur le réseau local via DDS.

## 3. Tester la boucle sur Ubuntu

Connecte le Quest et le PC au même réseau local. Si un VPN détourne le trafic
local, utilise le réseau local sans ce tunnel pour le test.

```bash
source /opt/ros/humble/setup.bash
sudo apt install ros-humble-rmw-cyclonedds-cpp ros-humble-cv-bridge \
  ros-humble-rqt-image-view python3-opencv
export RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
export ROS_DOMAIN_ID=0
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
ros2 topic list -t
ros2 run rqt_image_view rqt_image_view /quest/camera/left/image_raw
```

Pour afficher une image provenant d’un autre nœud, arrête la mire et publie
des JPEG de type `sensor_msgs/msg/CompressedImage` vers un des topics
`/quest/display/` ci-dessus.

## Dépannage

**Les topics du Quest n’apparaissent pas.** Vérifie le domaine ROS, le
pare-feu, la présence du Quest sur le même LAN et l’isolation Wi-Fi. Tu peux
indiquer l’IPv4 du PC comme pair DDS au casque. Exemple avec l’adresse
`192.168.1.118` :

```bash
adb shell am force-stop org.questros.video
adb shell am start -n org.questros.video/.MainActivity \
  --es dds_peer 192.168.1.118 --ei ros_domain_id 0 --ei camera_fps 8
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

Les scripts et les sources sont livrés pour compilation locale. La chaîne
Android/ROS 2 et les essais sur un Quest 3S restent à valider sur matériel.

Références : [Sensors for ROS](https://github.com/sloretz/sensors_for_ros) et
[Passthrough Camera API](https://developers.meta.com/vr/documentation/native/android/pca-native-overview/).
