# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# nga.inc -- sourced by board.env with HV_NGA=1 (test/ui_boot.sh): the surface manager and the Graphics Resource drivers
# the window server of a complete ROM needs, with the flags a device's board layer gives them;
# adaptation-arm64 board/am_media.cpp starts them.
N_SM="$SYM10/oss.FCL.sf.adapt.NokiaGraphics/graphicscompositionref/surfacemgrcommon"
N_GFX="$SYM10/oss.FCL.sf.os.graphics"
N_SML="$KLP/os/symbian-2010/${N_SM#$SYM10/}/src"
N_SG="$N_GFX/graphicsresourceservices"
mkdir -p "$KOUT/ngainc/graphics" "$KOUT/ngainc/sgresource"
cp "$N_GFX/graphicsutils/commongraphicsheaders/inc/surface.h" "$N_GFX/graphicsutils/commongraphicsheaders/inc/surfacetypes.h" \
  "$N_GFX/graphicshwdrivers/surfacemgr/inc/surfacemanager.h" "$KOUT/ngainc/graphics/"
for f in "$N_SG"/graphicsresourceimplementation/inc/* "$N_SG"/graphicsresourceinterface/inc/*; do ln -sf "$f" "$KOUT/ngainc/sgresource/"; done
N_SMI="-I$N_SM/src -I$N_SM/inc -I$KOUT/ngainc"
N_SGI="-I$N_SG/graphicsresourceimplementation/inc -I$KOUT/ngainc"
BOARD_RENFILES="$BOARD_RENFILES|$N_SML/surfacemanagerdriver.cpp:$N_SMI -DInitExtension=InitExtension_surfmgr -DKernelModuleEntry=KernelModuleEntry_surfmgr -DCreateLogicalDevice=CreateLogicalDevice_surfmgr"
BOARD_RENFILES="$BOARD_RENFILES|$N_SML/extension.cpp:$N_SMI"
for f in sgextension sgresource sgdevice sgchannel; do
  s="$N_SG/graphicsresourceimplementation/src/$f.cpp"; l="$KLP/os/symbian-2010/${s#$SYM10/}"; [ ! -f "$l" ] || s="$l"
  case $f in
    sgextension) fl="$N_SGI -DInitExtension=InitExtension_sgext -DKernelModuleEntry=KernelModuleEntry_sgext" ;;
    sgdevice) fl="$N_SGI -DCreateLogicalDevice=CreateLogicalDevice_sgdev -DKernelModuleEntry=KernelModuleEntry_sgdev" ;;
    *) fl="$N_SGI" ;;
  esac
  BOARD_RENFILES="$BOARD_RENFILES|$s:$fl"
done
# the display channel: the kernel's own logical driver and the bench's physical one (four composition buffers, as the
# a device's; DISPLAY_INC = the folder of the device layer's <drivers/display.h>)
N_D="-I${DISPLAY_INC:?} -I$EKA/include/drivers"
BOARD_RENFILES="$BOARD_RENFILES|$EKA/drivers/display/display.cpp:$N_D -DKernelModuleEntry=KernelModuleEntry_disp -DCreateLogicalDevice=CreateLogicalDevice_disp"
BOARD_RENFILES="$BOARD_RENFILES|$BOARD/../test/virt_dispchan.cpp:$N_D"
BOARD_RENFILES="$BOARD_RENFILES|$BOARD/am_input.cpp:$BOARD_DEFS "
BOARD_RENFILES="$BOARD_RENFILES|$BOARD/am_display.cpp:$BOARD_DEFS -DArm64StartDisplay=Arm64StartDisplay_virt"
unset s l fl f
