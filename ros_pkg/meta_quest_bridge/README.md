# Meta Quest Bridge

Paquet de lancement pour l’APK **Quest ROS 2 Video** en mode OpenXR.
ADB démarre l’application déjà installée sur le casque. La vidéo et les
données de suivi circulent entre le Quest et Ubuntu directement via DDS.

## Installation

Installe ADB sur Ubuntu si nécessaire. Branche le Quest et vérifie que
`adb devices -l` l’affiche à l’état `device`.

Place le dossier `meta_quest_bridge` dans le dossier `src` de ton workspace
ROS 2, puis exécute depuis la racine du workspace :

```bash
source /opt/ros/humble/setup.bash
colcon build --packages-select meta_quest_bridge
source install/setup.bash
```

## Démarrer le Quest

```bash
ros2 launch meta_quest_bridge quest_tracking.launch.py
```

Le launch utilise le domaine 63 et active les options exposées par la
version de l’APK installée. Une fois l’activité démarrée, ADB se termine
et le casque continue à publier via DDS.

| Argument | Défaut | Fonction |
|---|---|---|
| `head_pose` | `true` | Pose de la tête |
| `controller_pose` | `true` | Poses et recentrage des manettes |
| `controller_twist` | `true` | Vitesses des manettes |
| `joy` | `true` | Sticks, gâchettes et boutons |
| `camera` | `true` | Capture caméra du Quest |
| `camera_left` | `true` | Caméra gauche |
| `camera_right` | `true` | Caméra droite |
| `display` | `true` | Réception du retour vidéo |
| `camera_fps` | `8` | Cadence maximale par caméra |
| `ros_domain_id` | `63` | Domaine DDS du casque |
| `adb_serial` | vide | Numéro de série si plusieurs appareils sont branchés |

Pour ne recevoir que le suivi et les commandes des manettes :

```bash
ros2 launch meta_quest_bridge quest_tracking.launch.py camera:=false display:=false
```

Pour consulter les topics depuis Ubuntu, configure ce terminal sur le
même domaine et la même implémentation RMW que le casque :

```bash
export ROS_DOMAIN_ID=63 RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
ros2 topic list -t
```
