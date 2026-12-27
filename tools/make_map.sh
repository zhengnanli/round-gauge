#!/bin/sh
# Make map files for the SD card from OpenStreetMap data.
#
#   tools/make_map.sh folder region...      for example: tools/make_map.sh ~/maps us/california/norcal europe/monaco
#
# A region is a path of https://download.geofabrik.de/ such as europe/monaco. For the states of the USA,
# us/name is enough; California has two parts, us/california/norcal and us/california/socal. Copy the *.pmtiles files to the top folder of a FAT32 card.
# Needs curl, Java 21 or newer, and about 10 GB of free disk space. The first run also
# downloads 1.3 GB of coastlines and lakes.
set -eu
[ $# -ge 2 ] || { sed -n '2,10s/^# \{0,1\}//p' "$0"; exit 2; }
version=v0.10.2
checksum=f310bd0413e2e4512b27f4046d418664e8e1d3bf31603c2a70e23de06c167e4d
mkdir -p "$1"
cd "$1"
shift
sum() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
if [ ! -f planetiler.jar ] || [ "$(sum planetiler.jar)" != "$checksum" ]; then
    curl -fL -o planetiler.jar "https://github.com/onthegomap/planetiler/releases/download/$version/planetiler.jar"
    [ "$(sum planetiler.jar)" = "$checksum" ] || { echo "planetiler.jar is damaged"; exit 1; }
fi
for region in "$@"; do
    case $region in us/*) path=north-america/$region ;; *) path=$region ;; esac
    name=$(basename "$region")
    [ -f "$name.osm.pbf" ] || { curl -fL -o part "https://download.geofabrik.de/$path-latest.osm.pbf" && mv part "$name.osm.pbf"; }
    curl -fsSL -o "$name.poly" "https://download.geofabrik.de/$path.poly"
    java -Xmx"${MEMORY:-4g}" -jar planetiler.jar --osm-path="$name.osm.pbf" --polygon="$name.poly" --output="$name.pmtiles" \
        --force --download --minzoom=14 --maxzoom=14 --languages=en \
        --only-layers=landcover,water,waterway,building,transportation,transportation_name,poi
    ls -l "$PWD/$name.pmtiles"
done
