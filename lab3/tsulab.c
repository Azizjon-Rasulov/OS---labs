#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/timekeeping.h>

#define SESSION_START_UNIX 1799600400LL

static struct proc_dir_entry *tsulab_entry;

static int tsulab_show(struct seq_file *m, void *v)
{
	seq_printf(m, "Seconds until the session starts: %lld\n",
		   (long long)(SESSION_START_UNIX - ktime_get_real_seconds()));
	return 0;
}

DEFINE_PROC_SHOW_ATTRIBUTE(tsulab);

static int __init tsulab_init(void)
{
	tsulab_entry = proc_create("tsulab", 0444, NULL, &tsulab_proc_ops);
	if (!tsulab_entry)
		return -ENOMEM;

	pr_info("Welcome to the Tomsk State University\n");
	return 0;
}

static void __exit tsulab_exit(void)
{
	proc_remove(tsulab_entry);
	pr_info("Tomsk State University forever!\n");
}

module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");
