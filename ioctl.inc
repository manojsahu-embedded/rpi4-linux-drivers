static long ms_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	struct mseeprom *ee = container_of(f->private_data, struct mseeprom, misc);
	void __user *uarg = (void __user *)arg;

	switch (cmd) {
	case MSEE_GET_INFO: {
		struct msee_info info = { .size = ee->size, .pagesize = ee->pagesize };

		return copy_to_user(uarg, &info, sizeof(info)) ? -EFAULT : 0;
	}
	case MSEE_GET_POLLS:
		return put_user((__u32)READ_ONCE(ee->last_polls), (__u32 __user *)uarg);

	case MSEE_ERASE: {
		u8 *ff;
		u32 off;
		int ret = 0;

		if (!(f->f_mode & FMODE_WRITE))		/* opened read-only? */
			return -EBADF;

		ff = kmalloc(ee->pagesize, GFP_KERNEL);
		if (!ff)
			return -ENOMEM;
		memset(ff, 0xff, ee->pagesize);

		mutex_lock(&ee->lock);
		for (off = 0; off < ee->size; off += ee->pagesize) {
			if (fatal_signal_pending(current)) {	/* allow kill -9 during ~2 s erase */
				ret = -EINTR;
				break;
			}
			ret = ms_write_page(ee, off, ff, ee->pagesize);
			if (ret)
				break;
		}
		mutex_unlock(&ee->lock);
		kfree(ff);

		if (!ret)
			dev_info(&ee->client->dev, "erased %u bytes\n", ee->size);
		return ret;
	}
	default:
		return -ENOTTY;
	}
}

