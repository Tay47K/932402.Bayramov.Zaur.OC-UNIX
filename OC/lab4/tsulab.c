#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <linux/time.h>
#include <linux/timekeeping.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/random.h>

/* Начало сессии: 11 января 2027, 09:00 по Томску (UTC+7). */
#define SESSION_YEAR  2027
#define SESSION_MONTH 1
#define SESSION_DAY   11
#define SESSION_HOUR  9
#define TOMSK_UTC_OFFSET (7 * 3600)

/* Параметры очереди задаются программой. */
#define QUEUE_MAX_ACTIVE 2      /* сколько работ выполняется одновременно */
#define MIN_WORKS 3
#define MAX_WORKS 6
#define MIN_STAGES 2
#define MAX_STAGES 5
#define MIN_STAGE_MS 1000
#define MAX_STAGE_MS 2000

struct lab_work {
    struct work_struct work;
    unsigned int id;
    unsigned int stages;
    unsigned int stage_ms;
    unsigned int completed;     /* пишет только обработчик */
};

static struct proc_dir_entry *proc_file;
static struct workqueue_struct *queue;
static struct lab_work *works;
static unsigned int nr_works;
static bool stopping;           /* признак отмены, READ_ONCE/WRITE_ONCE */

static unsigned int rand_range(unsigned int min, unsigned int max)
{
    return min + get_random_u32() % (max - min + 1);
}

static void lab_work_handler(struct work_struct *work)
{
    struct lab_work *item = container_of(work, struct lab_work, work);
    unsigned int stage;

    for (stage = 0; stage < item->stages; ++stage) {
        if (READ_ONCE(stopping)) {
            pr_info("tsulab: work %u: cancelled before stage %u/%u\n",
                    item->id, stage + 1, item->stages);
            return;
        }
        pr_info("tsulab: work %u: stage %u/%u\n",
                item->id, stage + 1, item->stages);
        msleep(item->stage_ms);         /* поток засыпает, процессор свободен */
        item->completed = stage + 1;
    }
    pr_info("tsulab: work %u: finished\n", item->id);
}

static ssize_t procfile_read(struct file *file, char __user *buffer,
                             size_t buffer_length, loff_t *offset)
{
    char message[128];
    size_t length;
    time64_t session_start, now, left;

    if (*offset != 0)
        return 0;

    session_start = mktime64(SESSION_YEAR, SESSION_MONTH, SESSION_DAY,
                             SESSION_HOUR, 0, 0) - TOMSK_UTC_OFFSET;
    now = ktime_get_real_seconds();
    left = session_start - now;

    if (left > 0)
        snprintf(message, sizeof(message),
                 "Seconds until the session: %lld\n", (long long)left);
    else
        snprintf(message, sizeof(message), "The session has already started\n");

    length = min(strlen(message), buffer_length);

    if (copy_to_user(buffer, message, length))
        return -EFAULT;

    *offset += length;
    return length;
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 6, 0)
static const struct proc_ops proc_file_ops = {
    .proc_read = procfile_read,
};
#else
static const struct file_operations proc_file_ops = {
    .read = procfile_read,
};
#endif

static int __init tsulab_init(void)
{
    unsigned int i;

    queue = alloc_workqueue("tsulab_queue", WQ_UNBOUND, QUEUE_MAX_ACTIVE);
    if (!queue)
        return -ENOMEM;

    /* Объекты работ живут в динамической памяти до выгрузки модуля. */
    nr_works = rand_range(MIN_WORKS, MAX_WORKS);
    works = kcalloc(nr_works, sizeof(*works), GFP_KERNEL);
    if (!works) {
        destroy_workqueue(queue);
        return -ENOMEM;
    }

    proc_file = proc_create("tsulab", 0444, NULL, &proc_file_ops);
    if (!proc_file) {
        kfree(works);
        destroy_workqueue(queue);
        return -ENOMEM;
    }

    pr_info("Welcome to the Tomsk State University\n");
    pr_info("tsulab: queue created, max_active=%d, works=%u\n",
            QUEUE_MAX_ACTIVE, nr_works);

    for (i = 0; i < nr_works; ++i) {
        struct lab_work *item = &works[i];

        item->id = i + 1;
        item->stages = rand_range(MIN_STAGES, MAX_STAGES);
        item->stage_ms = rand_range(MIN_STAGE_MS, MAX_STAGE_MS);
        item->completed = 0;
        INIT_WORK(&item->work, lab_work_handler);

        pr_info("tsulab: work %u queued: %u stages, %u ms each\n",
                item->id, item->stages, item->stage_ms);
        queue_work(queue, &item->work);
    }

    /* Не ждём окончания работ: загрузка завершается сразу. */
    return 0;
}

static void __exit tsulab_exit(void)
{
    unsigned int i, finished = 0, cancelled = 0;

    /* 1. Убираем /proc-файл. */
    proc_remove(proc_file);

    /* 2. Просим выполняющиеся работы остановиться после текущего этапа. */
    WRITE_ONCE(stopping, true);

    /* 3. Отменяем ещё не начатые и дожидаемся выполняющихся. */
    for (i = 0; i < nr_works; ++i) {
        struct lab_work *item = &works[i];

        if (cancel_work_sync(&item->work)) {
            pr_info("tsulab: work %u: cancelled (not started)\n", item->id);
            cancelled++;
        } else if (item->completed == item->stages) {
            finished++;
        } else {
            pr_info("tsulab: work %u: stopped after %u/%u stages\n",
                    item->id, item->completed, item->stages);
            cancelled++;
        }
    }

    /* 4. Очередь пуста — уничтожаем её, затем освобождаем память. */
    destroy_workqueue(queue);
    kfree(works);

    pr_info("tsulab: all %u works done: %u finished, %u cancelled\n",
            nr_works, finished, cancelled);
    pr_info("Tomsk State University forever!\n");
}

module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("TSU lab: long works in a workqueue");
