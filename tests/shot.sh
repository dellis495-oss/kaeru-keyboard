cd /src
build/kaeru-keyboard > /tmp/kk.log 2>&1 &
sleep 1.5
gdbus call --session --dest sm.puri.OSK0 --object-path /sm/puri/OSK0 --method sm.puri.OSK0.SetVisible true
sleep 1
grim /src/build/shot.png
wayland-info 2>/dev/null | grep interface | head -60
cat /tmp/kk.log
kill %1
