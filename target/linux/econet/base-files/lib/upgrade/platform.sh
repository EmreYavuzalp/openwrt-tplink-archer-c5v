platform_check_image() {
	local board=$(board_name)

	case "$board" in
	tplink,archer-c5v|\
	chinamobile,gs3101|\
	dasan,h660gm-a-airtel|\
	dasan,h660gm-a-generic|\
	jiofiber,jcow407|\
	jiofiber,jcow414)
		return 0
		;;
	esac

	return 1
}

platform_do_upgrade() {
	local board=$(board_name)

	case "$board" in
	tplink,archer-c5v)
		# UBI layout: raw kernel slot (TP-Link v2 header + LZMA, so the vendor
		# bootloader can still decompress it) + UBI rootfs.
		CI_KERNPART="kernel"
		nand_do_upgrade "$1"
		;;
	chinamobile,gs3101|\
	dasan,h660gm-a-airtel|\
	dasan,h660gm-a-generic|\
	jiofiber,jcow407|\
	jiofiber,jcow414)
		CI_KERNPART="tclinux_kernel"
		nand_do_upgrade "$1"
		;;
	esac
}
