# SHORT is the name under the icon on a phone or tablet, where a long name is squeezed.
# Names that differ between the two games. Read by the other scripts; RA3_TITLE is "redalert3" (default) or "uprising".
case "${RA3_TITLE:-redalert3}" in
  redalert3) NAME="Red Alert 3"; SHORT="Red Alert 3"; PROGRAM=ra3_1.12.game; PATCH="patch 1.12"; PACKAGE=io.github.sausagerolls.redalert3; ICON=redalert3; ICON_FRONT=android-foreground; ICON_COLOUR="#A3180F" ;;
  uprising) NAME="Red Alert 3 Uprising"; SHORT="Uprising"; PROGRAM=ra3ep1_1.0.game; PATCH="version 1.0"; PACKAGE=io.github.sausagerolls.redalert3.uprising; ICON=uprising; ICON_FRONT=android-foreground-uprising; ICON_COLOUR="#241A5C" ;;
  *) echo "ERROR: RA3_TITLE must be redalert3 or uprising" >&2; exit 2 ;;
esac
