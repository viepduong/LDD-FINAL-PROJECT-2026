// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/version.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/moduleparam.h>

#define DEVICE_NAME "sbpipe"
#define NUM_DEVICES 2
#define BUFFER_SIZE 128
#define MIN_CAPACITY 64

static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "Ring buffer size per device in bytes (>= 64)");

struct sb_device {
	struct cdev cdev;
	dev_t devt;
	char buffer[BUFFER_SIZE];
	size_t data_size;
	char *buf;
	size_t head, count;
	unsigned int writers;
	struct mutex lock;
	wait_queue_head_t rq, wq;
};

static dev_t sb_base_devt;
static struct sb_device sb_devs[NUM_DEVICES];
static struct class *sb_class;

static int sb_open(struct inode *inode, struct file *filp)
{
	struct sb_device *dev;

	dev = container_of(inode->i_cdev, struct sb_device, cdev);
	filp->private_data = dev;
	pr_info("sbpipe%u: opened\n", MINOR(dev->devt));
	return 0;
}

static int sb_release(struct inode *inode, struct file *filp)
{
	struct sb_device *dev = filp->private_data;

	pr_info("sbpipe%u: released\n", MINOR(dev->devt));
	return 0;
}

static ssize_t sb_read(struct file *filp, char __user *buf,
		       size_t count, loff_t *ppos)
{
	struct sb_device *dev = filp->private_data;
	size_t available, not_copied, copied;

	if (count == 0)
		return 0;
	if (*ppos < 0 || *ppos > (loff_t)BUFFER_SIZE)
		return -EINVAL;
	if (*ppos >= (loff_t)dev->data_size)
		return 0; /* EOF */

	available = dev->data_size - (size_t)*ppos;
	if (count > available)
		count = available;

	not_copied = copy_to_user(buf, dev->buffer + (size_t)*ppos, count);
	copied = count - not_copied;
	if (copied == 0)
		return -EFAULT;

	*ppos += copied;
	return copied;
}

static ssize_t sb_write(struct file *filp, const char __user *buf,
			size_t count, loff_t *ppos)
{
	struct sb_device *dev = filp->private_data;
	size_t available, not_copied, copied;

	if (count == 0)
		return 0;
	if (*ppos < 0 || *ppos > (loff_t)BUFFER_SIZE)
		return -EINVAL;
	if (*ppos == (loff_t)BUFFER_SIZE)
		return -ENOSPC;

	available = BUFFER_SIZE - (size_t)*ppos;
	if (count > available)
		count = available;

	not_copied = copy_from_user(dev->buffer + (size_t)*ppos, buf, count);
	copied = count - not_copied;
	if (copied == 0)
		return -EFAULT;

	*ppos += copied;
	if (*ppos > (loff_t)dev->data_size)
		dev->data_size = (size_t)*ppos;

	return copied;
}

static loff_t sb_llseek(struct file *filp, loff_t offset, int whence)
{
	struct sb_device *dev = filp->private_data;
	loff_t base, new_pos;

	switch (whence) {
	case SEEK_SET:
		base = 0;
		break;
	case SEEK_CUR:
		base = filp->f_pos;
		break;
	case SEEK_END:
		base = (loff_t)dev->data_size;
		break;
	default:
		return -EINVAL;
	}

	if (offset < -base || offset > (loff_t)dev->data_size - base)
		return -EINVAL;

	new_pos = base + offset;
	filp->f_pos = new_pos;
	return new_pos;
}

static const struct file_operations sb_fops = {
	.owner = THIS_MODULE,
	.open = sb_open,
	.release = sb_release,
	.read = sb_read,
	.write = sb_write,
	.llseek = sb_llseek,
};

static int __init sb_init(void)
{
	struct device *dev;
	int ret, i;

	/* Từ chối yêu cầu nếu kích thước bộ đệm "capacity" cấp phát cho "ring buffer" nhỏ hơn ngưỡng tối thiểu (64 bytes) */
	if (capacity < MIN_CAPACITY) {
		pr_err("sbpipe: capacity must be >= %d\n", MIN_CAPACITY);
		return -EINVAL;
	}
	
	/* Cấp phát dải số gồm NUM_DEVICES (2) minor liên tiếp */
	ret = alloc_chrdev_region(&sb_base_devt, 0, NUM_DEVICES, DEVICE_NAME);
	if (ret < 0)
		return ret;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	sb_class = class_create(DEVICE_NAME);
#else
	sb_class = class_create(THIS_MODULE, DEVICE_NAME);
#endif
	if (IS_ERR(sb_class)) {
		ret = PTR_ERR(sb_class);
		goto err_region;
	}

	for (i = 0; i < NUM_DEVICES; i++) {
		sb_devs[i].devt = MKDEV(MAJOR(sb_base_devt), MINOR(sb_base_devt) + i);
		sb_devs[i].data_size = 0;

		sb_devs[i].buf = kzalloc(capacity, GFP_KERNEL);
		if (!sb_devs[i].buf) {
			ret = -ENOMEM;
			goto err_devices;
		}
		sb_devs[i].head = 0;
		sb_devs[i].count = 0;
		sb_devs[i].writers = 0;
		mutex_init(&sb_devs[i].lock);
		init_waitqueue_head(&sb_devs[i].rq);
		init_waitqueue_head(&sb_devs[i].wq);

		cdev_init(&sb_devs[i].cdev, &sb_fops);
		sb_devs[i].cdev.owner = THIS_MODULE;

		ret = cdev_add(&sb_devs[i].cdev, sb_devs[i].devt, 1);
		if (ret < 0) {
			kfree(sb_devs[i].buf);
			goto err_devices;
		}

		dev = device_create(sb_class, NULL, sb_devs[i].devt, NULL,
				    "sbpipe%d", i);
		if (IS_ERR(dev)) {
			cdev_del(&sb_devs[i].cdev);
			kfree(sb_devs[i].buf);
			ret = PTR_ERR(dev);
			goto err_devices;
		}

		pr_info("sbpipe: registered sbpipe%d (major=%u, minor=%u)\n",
			i, MAJOR(sb_devs[i].devt), MINOR(sb_devs[i].devt));
	}

	return 0;

err_devices:
	/* Dọn dẹp ngược lại các thiết bị đã tạo thành công trước khi gặp lỗi */
	while (--i >= 0) {
		device_destroy(sb_class, sb_devs[i].devt);
		cdev_del(&sb_devs[i].cdev);
		kfree(sb_devs[i].buf);
	}
	class_destroy(sb_class);
err_region:
	unregister_chrdev_region(sb_base_devt, NUM_DEVICES);
	return ret;
}

static void __exit sb_exit(void)
{
	int i;

	for (i = 0; i < NUM_DEVICES; i++) {
		device_destroy(sb_class, sb_devs[i].devt);
		cdev_del(&sb_devs[i].cdev);
		kfree(sb_devs[i].buf);
	}
	class_destroy(sb_class);
	unregister_chrdev_region(sb_base_devt, NUM_DEVICES);
	pr_info("sbpipe: unregistered all devices\n");
}

module_init(sb_init);
module_exit(sb_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("SV: PHAN DANG DUONG (23020797)");
MODULE_DESCRIPTION("Modern sbpipe character driver (multi-device)");
