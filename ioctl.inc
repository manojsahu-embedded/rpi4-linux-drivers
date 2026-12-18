static long ms_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	unsigned int len;

	switch (cmd) {
	case MSCHAR_CLEAR:
		mutex_lock(&ms_lock);
		memset(kbuf, 0, BUF_SIZE);
		data_len = 0;
		mutex_unlock(&ms_lock);
		pr_info("mschar: buffer cleared\n");
		return 0;
	case MSCHAR_GET_LEN:
		mutex_lock(&ms_lock);
		len = data_len;
		mutex_unlock(&ms_lock);
		if (copy_to_user((unsigned int __user *)arg, &len, sizeof(len)))
			return -EFAULT;
		return 0;
	default:
		return -ENOTTY;
	}
}

