#!/system/bin/sh
# load the front-camera stack (vendor modules + patched ccs/s5p-fimc from /data/local/tmp)
M=/vendor/lib/modules
modprobe -d $M v4l2-fwnode v4l2-async exynos4-is-common v4l2-cci ccs-pll >/dev/null 2>&1
for m in v4l2-async v4l2-fwnode exynos4-is-common v4l2-cci; do insmod $M/$m.ko 2>/dev/null; done
rmmod ccs 2>/dev/null; rmmod ccs_pll 2>/dev/null
insmod /data/local/tmp/ccs-pll.ko; insmod /data/local/tmp/ccs.ko
modprobe -d $M s5p-csis exynos-fimc-lite >/dev/null 2>&1
rmmod s5p_fimc 2>/dev/null; insmod /data/local/tmp/s5p-fimc.ko
sleep 2
ls /dev/media0 /dev/video6
