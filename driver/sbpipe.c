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
#include <linux/minmax.h>
#include <linux/poll.h>

#define DEVICE_NAME "sbpipe"
#define NUM_DEVICES 2
#define MIN_CAPACITY 64

static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "Ring buffer size per device in bytes (>= 64)");

struct sb_device {
	struct cdev cdev;
	dev_t devt;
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
	stream_open(inode, filp);
	mutex_lock(&dev->lock);
	if (filp->f_mode & FMODE_WRITE)
		dev->writers++;

	mutex_unlock(&dev->lock);
	pr_debug("sbpipe%u: opened\n", MINOR(dev->devt));
	return 0;
}

static int sb_release(struct inode *inode, struct file *filp)
{
	struct sb_device *dev = filp->private_data;
	mutex_lock(&dev->lock);
	if (filp->f_mode & FMODE_WRITE)
		dev->writers--;
	mutex_unlock(&dev->lock);
	wake_up_interruptible(&dev->rq);
	pr_debug("sbpipe%u: released\n", MINOR(dev->devt));
	return 0;
}

static ssize_t sb_read(struct file *filp, char __user *buf,
		       size_t count, loff_t *ppos)
{
	struct sb_device *dev = filp->private_data;
	size_t n, first;
	if (count == 0)
		return 0;

	if (mutex_lock_interruptible(&dev->lock))
		return -ERESTARTSYS;

	while (dev->count == 0) {
		if (dev->writers == 0) {
			mutex_unlock(&dev->lock);
			return 0;
		}

		mutex_unlock(&dev->lock);
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;

		if (wait_event_interruptible(dev->rq, READ_ONCE(dev->count) > 0 || READ_ONCE(dev->writers) == 0))
			return -ERESTARTSYS;

		if (mutex_lock_interruptible(&dev->lock))
			return -ERESTARTSYS;
	}

	n = min_t(size_t, count, dev->count);
	first = min_t(size_t, n, capacity - dev->head);
	if (copy_to_user(buf, dev->buf + dev->head, first)) {
		mutex_unlock(&dev->lock);
		return -EFAULT;
	}

	if (n > first) {
		if (copy_to_user(buf + first, dev->buf, n - first)) {
			mutex_unlock(&dev->lock);
			return -EFAULT;
		}
	}

	dev->head = (dev->head + n) % capacity;
	dev->count -= n;
	mutex_unlock(&dev->lock);
	wake_up_interruptible(&dev->wq);
	return n;
}

static ssize_t sb_write(struct file *filp, const char __user *buf,
			size_t count, loff_t *ppos)
{
	struct sb_device *dev = filp->private_data;
	size_t n, tail, first, available, need;

	if (count == 0)
		return 0;

	if (mutex_lock_interruptible(&dev->lock))
		return -ERESTARTSYS;
	
	need = (count <= 64) ? count : 1;
	while (capacity - dev->count < need) {
		mutex_unlock(&dev->lock);
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;

		if (wait_event_interruptible(dev->wq, capacity - READ_ONCE(dev->count) >= need))
			return -ERESTARTSYS;

		if (mutex_lock_interruptible(&dev->lock))
			return -ERESTARTSYS;
	}

	available = capacity - dev->count;
	n = min_t(size_t, count, available);
	tail = (dev->head + dev->count) % capacity;
	first = min_t(size_t, n, capacity - tail);
	if (copy_from_user(dev->buf + tail, buf, first)) {
		mutex_unlock(&dev->lock);
		return -EFAULT;
	}

	if (n > first) {
		if (copy_from_user(dev->buf, buf + first, n - first)) {
			mutex_unlock(&dev->lock);
			return -EFAULT;
		}
	}
	dev->count += n;
	mutex_unlock(&dev->lock);
	wake_up_interruptible(&dev->rq);
	return n;
}

static __poll_t sb_poll(struct file *filp, poll_table *wait) 
{
	struct sb_device *dev = filp->private_data;
	__poll_t mask = 0;
	poll_wait(filp, &dev->rq, wait);
	poll_wait(filp, &dev->wq, wait);
	mutex_lock(&dev->lock);
	if (dev->count > 0)
		mask |= EPOLLIN | EPOLLRDNORM;

	if (capacity - dev->count >= 1)
		mask |= EPOLLOUT | EPOLLWRNORM;

	if (dev->count == 0 && dev->writers == 0)
		mask |= EPOLLHUP;

	mutex_unlock(&dev->lock);
	return mask;
}

static const struct file_operations sb_fops = {
	.owner = THIS_MODULE,
	.open = sb_open,
	.release = sb_release,
	.read = sb_read,
	.write = sb_write,
	.poll = sb_poll,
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
