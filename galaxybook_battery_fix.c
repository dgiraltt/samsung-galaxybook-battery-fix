// SPDX-License-Identifier: GPL-2.0
/*
 * galaxybook_battery_fix.c - Kernel-space fix for missing BAT1/ADP1 on
 * Samsung Galaxy Book laptops booted without the charger connected.
 *
 * Root cause (confirmed in Galaxy Book4 DSDT H_EC._REG / MBFD):
 *   On an unplugged cold boot when battery charge is >= 30% (0x1E), the EC
 *   temporarily fakes AC power (PWRS=1, WDC0=0x81), causing ADP1._STA and
 *   BAT1._STA to return 0 during Linux's initial ACPI bus scan. Linux therefore
 *   marks both devices unenumerated (flags.visited = 0) and skips binding the
 *   ac and battery drivers.
 *
 *   Shortly afterward, either samsung-galaxybook's initial CSFI/CSXI ACPI call
 *   or EC query _Q74 runs H_EC.MBFD(1), which clears WDC0, restores PWRS, and
 *   emits Notify(ADP1, 1) and Notify(BAT1, 1) (Device Check). Linux ignores
 *   Device Check notifications on devices without hotplug scan handlers.
 *
 * Fix:
 *   On any Samsung Electronics laptop where ACPI0003 (AC) or PNP0C0A (battery)
 *   was left unenumerated during early boot, register an ACPI_SYSTEM_NOTIFY
 *   handler for Device/Bus Check plus a bounded startup check, and invoke
 *   acpi_bus_scan() under acpi_scan_lock once _STA reports present.
 *
 *   - No acpi_configfs or dummy SSDT required
 *   - Compatible with Secure Boot / kernel lockdown (when signed or mainlined)
 *   - Safe no-op on models/boots where AC and battery are already enumerated
 */

#include <linux/acpi.h>
#include <linux/dmi.h>
#include <linux/init.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/workqueue.h>

#define DRV_NAME "galaxybook_battery_fix"
#define MAX_HANDLES 4
#define MAX_RETRIES 20

static const struct dmi_system_id galaxybook_dmi_table[] = {
	{
		.ident = "Samsung Electronics laptop",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "SAMSUNG ELECTRONICS CO., LTD."),
		},
	},
	{ }
};
MODULE_DEVICE_TABLE(dmi, galaxybook_dmi_table);

struct tracked_dev {
	acpi_handle handle;
	const char *hid;
	bool notify_installed;
};

static struct tracked_dev tracked[MAX_HANDLES];
static int num_tracked;
static struct delayed_work rescan_work;
static int retries_left = MAX_RETRIES;

static void rescan_work_fn(struct work_struct *work)
{
	bool any_still_hidden = false;
	int i;

	for (i = 0; i < num_tracked; i++) {
		acpi_handle handle = tracked[i].handle;
		struct acpi_device *adev;
		unsigned long long sta = 0;
		acpi_status status;
		bool already_enumerated;

		acpi_scan_lock_acquire();
		adev = acpi_get_acpi_dev(handle);
		already_enumerated = acpi_device_enumerated(adev);
		acpi_dev_put(adev);

		if (already_enumerated) {
			acpi_scan_lock_release();
			continue;
		}

		status = acpi_evaluate_integer(handle, "_STA", NULL, &sta);
		if (ACPI_FAILURE(status)) {
			pr_warn(DRV_NAME ": %s _STA evaluation failed: %s\n",
				tracked[i].hid, acpi_format_exception(status));
			acpi_scan_lock_release();
			continue;
		}

		if (sta & ACPI_STA_DEVICE_PRESENT) {
			int ret = acpi_bus_scan(handle);

			pr_info(DRV_NAME ": rescanned %s (_STA=0x%llx, ret=%d)\n",
				tracked[i].hid, sta, ret);
		} else {
			pr_debug(DRV_NAME ": %s still reports _STA=0x%llx, waiting\n",
				 tracked[i].hid, sta);
			any_still_hidden = true;
		}

		acpi_scan_lock_release();
	}

	if (any_still_hidden && retries_left > 0) {
		retries_left--;
		schedule_delayed_work(&rescan_work, msecs_to_jiffies(1000));
	}
}

static void galaxybook_acpi_notify(acpi_handle handle, u32 event, void *data)
{
	const char *hid = data;

	if (event == ACPI_NOTIFY_DEVICE_CHECK || event == ACPI_NOTIFY_BUS_CHECK) {
		pr_info(DRV_NAME ": received ACPI notify 0x%x for %s, scheduling rescan\n",
			event, hid);
		mod_delayed_work(system_wq, &rescan_work, 0);
	}
}

static acpi_status collect_device_cb(acpi_handle handle, u32 lvl,
				     void *context, void **rv)
{
	const char *hid = context;

	if (num_tracked < MAX_HANDLES) {
		tracked[num_tracked].handle = handle;
		tracked[num_tracked].hid = hid;
		tracked[num_tracked].notify_installed = false;
		num_tracked++;
	}
	return AE_OK;
}

static int __init galaxybook_battery_fix_init(void)
{
	bool need_rescan = false;
	int i;

	if (!dmi_check_system(galaxybook_dmi_table))
		return -ENODEV;

	INIT_DELAYED_WORK(&rescan_work, rescan_work_fn);

	acpi_get_devices("ACPI0003", collect_device_cb, "ACPI0003", NULL);
	acpi_get_devices("PNP0C0A", collect_device_cb, "PNP0C0A", NULL);

	if (num_tracked == 0)
		return -ENODEV;

	for (i = 0; i < num_tracked; i++) {
		struct acpi_device *adev;
		bool enumerated;

		acpi_scan_lock_acquire();
		adev = acpi_get_acpi_dev(tracked[i].handle);
		enumerated = acpi_device_enumerated(adev);
		acpi_dev_put(adev);
		acpi_scan_lock_release();

		if (!enumerated) {
			acpi_status st;

			need_rescan = true;
			pr_info(DRV_NAME ": %s was not enumerated at boot, hooking rescan\n",
				tracked[i].hid);

			st = acpi_install_notify_handler(tracked[i].handle,
							 ACPI_SYSTEM_NOTIFY,
							 galaxybook_acpi_notify,
							 (void *)tracked[i].hid);
			if (ACPI_SUCCESS(st))
				tracked[i].notify_installed = true;
			else
				pr_warn(DRV_NAME ": failed to install notify handler on %s: %s\n",
					tracked[i].hid, acpi_format_exception(st));
		}
	}

	if (need_rescan)
		schedule_delayed_work(&rescan_work, msecs_to_jiffies(200));

	return 0;
}

static void __exit galaxybook_battery_fix_exit(void)
{
	int i;

	for (i = 0; i < num_tracked; i++) {
		if (tracked[i].notify_installed)
			acpi_remove_notify_handler(tracked[i].handle,
						   ACPI_SYSTEM_NOTIFY,
						   galaxybook_acpi_notify);
	}
	cancel_delayed_work_sync(&rescan_work);
}

module_init(galaxybook_battery_fix_init);
module_exit(galaxybook_battery_fix_exit);

MODULE_AUTHOR("Samsung Galaxy Book Linux Contributors");
MODULE_DESCRIPTION("Rescan hidden ACPI battery/AC devices on Samsung Galaxy Book laptops");
MODULE_LICENSE("GPL");
