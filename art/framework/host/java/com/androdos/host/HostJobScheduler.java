// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IServiceConnection;
import android.app.Notification;
import android.app.job.IJobCallback;
import android.app.job.IJobScheduler;
import android.app.job.IJobService;
import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.app.job.JobWorkItem;
import android.app.job.PendingJobReasonsInfo;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ParceledListSlice;
import android.content.pm.ServiceInfo;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.RemoteException;
import android.os.SystemClock;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code IJobScheduler} ({@code jobscheduler}). Jobs are
 * scheduled, replaced, listed and cancelled per namespace as JobSchedulerService
 * does, with its checks (the job's service must be the app's own and require
 * BIND_JOB_SERVICE; at most 150 jobs per app).
 *
 * <p>A job runs when its time came (minimum latency, or the window of its
 * period) and what it needs is there: the network it asks for
 * ({@link HostNetwork}); the PC counts as charging with enough battery and
 * storage. It never counts as idle, so a job that needs that waits for its
 * deadline, if it has one. A job that waits for changed content
 * (addTriggerContentUri) stays pending. As on a device, its service is
 * bound ({@link HostServiceRecords}), started with JobParameters, and a job
 * that asks for it runs again after its backoff; work enqueued to a job is
 * handed out one item at a time.
 *
 * <p>Jobs live as long as the app's process, as its alarms do
 * ({@link HostAlarmManager}), also in the background ({@link HostBackground});
 * once it ended the app schedules them again, as after a force stop.
 */
final class HostJobScheduler extends IJobScheduler.Default {
    static final String DESCRIPTOR = "android.app.job.IJobScheduler";
    static final String SERVICE = "jobscheduler";
    // JobSchedulerService.MAX_JOBS_PER_APP.
    static final int MAX_JOBS_PER_APP = 150;
    private static final long NETWORK_POLL_MILLIS = 5000;
    private final Binder binder = new Binder(DESCRIPTOR);
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final String packageName;
    private final Map<String, Map<Integer, Job>> namespaces = new HashMap<>();
    private final List<Run> running = new ArrayList<>();
    private static volatile HostJobScheduler instance;
    private int nextWorkId = 1;

    /** One scheduled job (JobStatus). */
    private final class Job implements Runnable {
        final String namespace;
        final JobInfo info;
        final List<JobWorkItem> work = new ArrayList<>();
        final List<JobWorkItem> executing = new ArrayList<>();
        long earliest;
        long latest = Long.MAX_VALUE;
        int failures;

        Job(String namespace, JobInfo info) {
            this.namespace = namespace;
            this.info = info;
            long now = SystemClock.elapsedRealtime();
            if (info.isPeriodic()) {
                latest = now + info.getIntervalMillis();
                earliest = latest - info.getFlexMillis();
            } else {
                earliest = now + (info.hasEarlyConstraint() ? info.getMinLatencyMillis() : 0);
                latest = info.hasLateConstraint() ? now + info.getMaxExecutionDelayMillis() : Long.MAX_VALUE;
            }
        }

        boolean overdue() {
            return latest != Long.MAX_VALUE && !info.isPeriodic() && SystemClock.elapsedRealtime() >= latest;
        }

        /** Why it cannot run now, or 0. */
        int waitsFor() {
            if (SystemClock.elapsedRealtime() < earliest) {
                return JobScheduler.PENDING_JOB_REASON_CONSTRAINT_MINIMUM_LATENCY;
            }
            if (overdue()) {
                return 0;
            }
            if (info.isRequireDeviceIdle()) {
                return JobScheduler.PENDING_JOB_REASON_CONSTRAINT_DEVICE_IDLE;
            }
            if (info.getTriggerContentUris() != null) {
                return JobScheduler.PENDING_JOB_REASON_CONSTRAINT_CONTENT_TRIGGER;
            }
            if (info.getRequiredNetwork() != null) {
                HostNetwork.State network = HostNetwork.now();
                if (!network.connected() || !info.getRequiredNetwork().canBeSatisfiedBy(network.capabilities())) {
                    return JobScheduler.PENDING_JOB_REASON_CONSTRAINT_CONNECTIVITY;
                }
            }
            return 0;
        }

        /** Looks again when something can have changed. */
        void plan() {
            handler.removeCallbacks(this);
            long now = SystemClock.elapsedRealtime();
            int reason = waitsFor();
            long wait = reason == 0 ? 0 : now < earliest ? earliest - now
                    : reason == JobScheduler.PENDING_JOB_REASON_CONSTRAINT_CONNECTIVITY ? NETWORK_POLL_MILLIS : -1;
            if (latest != Long.MAX_VALUE && !info.isPeriodic()) {
                long deadline = Math.max(0, latest - now);
                wait = wait < 0 ? deadline : Math.min(wait, deadline);
            }
            if (wait >= 0) {
                handler.postDelayed(this, wait);
            }
        }

        @Override
        public void run() {
            Run started = null;
            synchronized (HostJobScheduler.this) {
                if (jobs(namespace).get(info.getId()) != this || find(this) != null) {
                    return;
                }
                if (waitsFor() != 0) {
                    plan();
                    return;
                }
                started = new Run(this);
                running.add(started);
            }
            started.bind();
        }
    }

    /** One execution of a job (JobServiceContext): the bound service, and what it answers. */
    private final class Run extends IJobCallback.Stub {
        final Job job;
        final JobParameters parameters;
        IJobService service;
        boolean stopped;  // cancelled: nothing it answers counts
        boolean ended;
        private int notification;

        Run(Job job) {
            this.job = job;
            JobInfo info = job.info;
            HostNetwork.State network = info.getRequiredNetwork() == null ? null : HostNetwork.now();
            parameters = new JobParameters(asBinder(), job.namespace, info.getId(), info.getExtras(), info.getTransientExtras(),
                    info.getClipData(), info.getClipGrantFlags(), job.overdue(), info.isExpedited(), info.isUserInitiated(), null, null,
                    network != null && network.connected() ? HostNetwork.network() : null);
        }

        private final IServiceConnection connection = new IServiceConnection.Stub() {
            @Override public void connected(ComponentName name, IBinder binder, boolean dead) {
                synchronized (HostJobScheduler.this) {
                    if (ended || service != null || binder == null) {
                        return;
                    }
                    service = IJobService.Stub.asInterface(binder);
                }
                HostLog.record("jobscheduler.start " + name.getShortClassName() + " " + job.info.getId());
                try {
                    service.startJob(parameters);
                } catch (RemoteException e) {
                    end(false);
                }
            }
        };

        void bind() {
            Intent intent = new Intent().setComponent(job.info.getService());
            if (HostServiceRecords.bind(intent, null, connection, android.content.Context.BIND_AUTO_CREATE) != 1) {
                HostLog.record("jobscheduler.bind failed " + job.info.getService());
                end(false);
            }
        }

        /** The execution is over; {@code again}: the job asked to run once more. */
        void end(boolean again) {
            synchronized (HostJobScheduler.this) {
                if (ended) {
                    return;
                }
                ended = true;
                running.remove(this);
                if (jobs(job.namespace).get(job.info.getId()) == job) {
                    finished(job, again);
                }
            }
            HostLog.record("jobscheduler.end " + job.info.getId() + (again ? " again" : ""));
            HostServiceRecords.unbind(connection);
            if (notification != 0) {
                HostNotifications.cancel(null, notification, true);
            }
        }

        /** onStopJob, for a job that was cancelled. */
        void stop() {
            stopped = true;
            parameters.setStopReason(JobParameters.STOP_REASON_CANCELLED_BY_APP, JobParameters.INTERNAL_STOP_REASON_CANCELED, "canceled");
            IJobService told = service;
            if (told == null) {
                end(false);
                return;
            }
            try {
                told.stopJob(parameters);
            } catch (RemoteException e) {
                end(false);
            }
        }

        @Override
        public void acknowledgeStartMessage(int jobId, boolean ongoing) {
            if (!ongoing) {
                end(false);
            }
        }

        @Override
        public void acknowledgeStopMessage(int jobId, boolean reschedule) {
            end(false);
        }

        @Override
        public void jobFinished(int jobId, boolean reschedule) {
            end(reschedule && !stopped);
        }

        @Override
        public JobWorkItem dequeueWork(int jobId) {
            synchronized (HostJobScheduler.this) {
                if (ended || stopped) {
                    return null;
                }
                if (!job.work.isEmpty()) {
                    JobWorkItem item = job.work.remove(0);
                    item.bumpDeliveryCount();
                    job.executing.add(item);
                    return item;
                }
                if (!job.executing.isEmpty()) {
                    return null;
                }
            }
            end(false);  // the last work was completed
            return null;
        }

        @Override
        public boolean completeWork(int jobId, int workId) {
            synchronized (HostJobScheduler.this) {
                for (int i = 0; i < job.executing.size(); i++) {
                    if (job.executing.get(i).getWorkId() == workId) {
                        job.executing.remove(i);
                        return true;
                    }
                }
                return false;
            }
        }

        @Override
        public void setNotification(int jobId, int id, Notification shown, int endPolicy) {
            notification = endPolicy == JobService.JOB_END_NOTIFICATION_POLICY_REMOVE ? id : 0;
            HostNotificationManager.get().postForeground(id, shown);
        }

        @Override
        public void acknowledgeGetTransferredDownloadBytesMessage(int jobId, int workId, long bytes) {}

        @Override
        public void acknowledgeGetTransferredUploadBytesMessage(int jobId, int workId, long bytes) {}

        @Override
        public void updateEstimatedNetworkBytes(int jobId, JobWorkItem item, long down, long up) {}

        @Override
        public void updateTransferredNetworkBytes(int jobId, JobWorkItem item, long down, long up) {}

        @Override
        public void handleAbandonedJob(int jobId) {
            end(false);
        }
    }

    HostJobScheduler(String packageName) {
        this.packageName = packageName;
        binder.attachInterface(this, DESCRIPTOR);
        instance = this;
    }

    /** Whether one of the app's jobs runs now. */
    static boolean working() {
        HostJobScheduler jobs = instance;
        return jobs != null && !jobs.getStartedJobs().isEmpty();
    }

    private Run find(Job job) {
        for (Run run : running) {
            if (run.job == job) {
                return run;
            }
        }
        return null;
    }

    /** JobSchedulerService.onJobCompletedLocked: gone, or planned for its backoff or next period. */
    private void finished(Job job, boolean again) {
        JobInfo info = job.info;
        long now = SystemClock.elapsedRealtime();
        job.work.addAll(0, job.executing);
        job.executing.clear();
        if (again) {
            job.failures++;
            long initial = Math.max(JobInfo.getMinBackoffMillis(), info.getInitialBackoffMillis());
            long backoff = info.getBackoffPolicy() == JobInfo.BACKOFF_POLICY_LINEAR ? initial * job.failures
                    : (long) Math.scalb((float) initial, Math.min(30, job.failures - 1));
            job.earliest = now + Math.min(backoff, JobInfo.MAX_BACKOFF_DELAY_MILLIS);
            job.latest = Long.MAX_VALUE;
        } else if (info.isPeriodic()) {
            job.failures = 0;
            // The window of the next period, never the rest of this one.
            long next = Math.max(job.latest == Long.MAX_VALUE ? now : job.latest, now);
            job.latest = next + info.getIntervalMillis();
            job.earliest = job.latest - info.getFlexMillis();
        } else if (!job.work.isEmpty()) {
            job.earliest = now;  // enqueued while it ended
        } else {
            jobs(job.namespace).remove(info.getId());
            return;
        }
        job.plan();
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static String key(String namespace) {
        return namespace == null ? "" : namespace;
    }

    private Map<Integer, Job> jobs(String namespace) {
        Map<Integer, Job> jobs = namespaces.get(key(namespace));
        if (jobs == null) {
            jobs = new LinkedHashMap<>();
            namespaces.put(key(namespace), jobs);
        }
        return jobs;
    }

    private int count() {
        int n = 0;
        for (Map<Integer, Job> jobs : namespaces.values()) {
            n += jobs.size();
        }
        return n;
    }

    private void check(JobInfo job) {
        ComponentName service = job.getService();
        if (service == null || !packageName.equals(service.getPackageName())) {
            throw new IllegalArgumentException("Cannot schedule job in another package: " + service);
        }
        ServiceInfo info = HostActivityLauncher.packages().getServiceInfo(service, 0, 0);
        if (info == null) {
            throw new IllegalArgumentException("No such service " + service);
        }
        if (!JobService.PERMISSION_BIND.equals(info.permission)) {
            throw new IllegalArgumentException("Scheduled service " + service + " does not require android.permission.BIND_JOB_SERVICE permission");
        }
    }

    @Override
    public int schedule(String namespace, JobInfo job) {
        return schedule(namespace, job, null);
    }

    /** A job with the ID of another replaces it, and stops it when it runs. */
    private int schedule(String namespace, JobInfo info, JobWorkItem work) {
        check(info);
        Run replaced = null;
        synchronized (this) {
            Map<Integer, Job> jobs = jobs(namespace);
            Job before = jobs.get(info.getId());
            if (before == null && count() >= MAX_JOBS_PER_APP) {
                throw new IllegalStateException("Apps may not schedule more than " + MAX_JOBS_PER_APP + " distinct jobs");
            }
            if (work != null) {
                work.setWorkId(nextWorkId++);
            }
            if (before != null && work != null && before.info.equals(info)) {
                before.work.add(work);  // it is the same job, also while it runs
                if (find(before) == null) {
                    before.plan();
                }
                return JobScheduler.RESULT_SUCCESS;
            }
            Job job = new Job(namespace, info);
            if (before != null) {
                handler.removeCallbacks(before);
                replaced = find(before);
                if (work != null) {
                    job.work.addAll(before.executing);
                    job.work.addAll(before.work);
                }
            }
            if (work != null) {
                job.work.add(work);
            }
            jobs.put(info.getId(), job);
            job.plan();
        }
        HostLog.record("jobscheduler.schedule " + info.getService().getShortClassName() + " " + info.getId());
        if (replaced != null) {
            replaced.stop();
        }
        return JobScheduler.RESULT_SUCCESS;
    }

    @Override
    public int enqueue(String namespace, JobInfo job, JobWorkItem work) {
        if (work == null) {
            throw new NullPointerException("work is null");
        }
        return schedule(namespace, job, work);
    }

    @Override
    public int scheduleAsPackage(String namespace, JobInfo job, String packageName, int userId, String tag) {
        if (!this.packageName.equals(packageName)) {
            throw new SecurityException("Caller may not schedule jobs for " + packageName);
        }
        return schedule(namespace, job);
    }

    /** Jobs taken from the list; those that run are told to stop. */
    private void cancel(List<Job> jobs) {
        List<Run> stop = new ArrayList<>();
        synchronized (this) {
            for (Job job : jobs) {
                handler.removeCallbacks(job);
                jobs(job.namespace).remove(job.info.getId());
                Run run = find(job);
                if (run != null) {
                    stop.add(run);
                }
            }
        }
        for (Run run : stop) {
            run.stop();
        }
    }

    @Override
    public void cancel(String namespace, int jobId) {
        List<Job> jobs = new ArrayList<>();
        synchronized (this) {
            Job job = jobs(namespace).get(jobId);
            if (job != null) {
                jobs.add(job);
            }
        }
        cancel(jobs);
    }

    @Override
    public void cancelAll() {
        List<Job> jobs = new ArrayList<>();
        synchronized (this) {
            for (Map<Integer, Job> of : namespaces.values()) {
                jobs.addAll(of.values());
            }
        }
        cancel(jobs);
    }

    @Override
    public void cancelAllInNamespace(String namespace) {
        List<Job> jobs;
        synchronized (this) {
            jobs = new ArrayList<>(jobs(namespace).values());
        }
        cancel(jobs);
    }

    private static List<JobInfo> infos(Map<Integer, Job> jobs) {
        List<JobInfo> infos = new ArrayList<>();
        for (Job job : jobs.values()) {
            infos.add(job.info);
        }
        return infos;
    }

    @Override
    public synchronized Map<String, ParceledListSlice<JobInfo>> getAllPendingJobs() {
        Map<String, ParceledListSlice<JobInfo>> all = new HashMap<>();
        for (Map.Entry<String, Map<Integer, Job>> e : namespaces.entrySet()) {
            all.put(e.getKey().isEmpty() ? null : e.getKey(), new ParceledListSlice<>(infos(e.getValue())));
        }
        return all;
    }

    @Override
    public synchronized ParceledListSlice<JobInfo> getAllPendingJobsInNamespace(String namespace) {
        return new ParceledListSlice<>(infos(jobs(namespace)));
    }

    @Override
    public synchronized JobInfo getPendingJob(String namespace, int jobId) {
        Job job = jobs(namespace).get(jobId);
        return job == null ? null : job.info;
    }

    @Override
    public synchronized int getPendingJobReason(String namespace, int jobId) {
        Job job = jobs(namespace).get(jobId);
        if (job == null) {
            return JobScheduler.PENDING_JOB_REASON_INVALID_JOB_ID;
        }
        if (find(job) != null) {
            return JobScheduler.PENDING_JOB_REASON_EXECUTING;
        }
        int reason = job.waitsFor();
        return reason == 0 ? JobScheduler.PENDING_JOB_REASON_UNDEFINED : reason;
    }

    @Override
    public synchronized int[] getPendingJobReasons(String namespace, int jobId) {
        return new int[] {getPendingJobReason(namespace, jobId)};
    }

    @Override
    public List<PendingJobReasonsInfo> getPendingJobReasonsHistory(String namespace, int jobId) {
        return new ArrayList<>();
    }

    @Override
    public synchronized List<JobInfo> getStartedJobs() {
        List<JobInfo> started = new ArrayList<>();
        for (Run run : running) {
            started.add(run.job.info);
        }
        return started;
    }

    @Override
    public boolean canRunUserInitiatedJobs(String packageName) {
        return hasRunUserInitiatedJobsPermission(packageName, 0);
    }

    @Override
    public boolean hasRunUserInitiatedJobsPermission(String packageName, int userId) {
        return this.packageName.equals(packageName)
                && HostPermissions.holds(android.Manifest.permission.RUN_USER_INITIATED_JOBS, android.os.Process.myUid());
    }
}
