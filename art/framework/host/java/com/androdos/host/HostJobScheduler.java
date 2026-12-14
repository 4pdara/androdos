// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.job.IJobScheduler;
import android.app.job.JobInfo;
import android.app.job.JobScheduler;
import android.app.job.JobWorkItem;
import android.content.pm.ParceledListSlice;
import android.os.Binder;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code IJobScheduler} ({@code jobscheduler}), which
 * {@link JobScheduler} needs (without it the manager is null; WorkManager,
 * for one, asks it for its pending jobs when the app starts). Jobs are
 * scheduled, replaced, listed and cancelled per namespace as JobSchedulerService
 * does, with its checks (the job's service must be the app's own; at most
 * 150 jobs per app). AndroDos does not run jobs yet: a scheduled job stays
 * pending while the app's process runs (as one whose constraints are not
 * met), and {@link #getPendingJobReason} says so (PENDING_JOB_REASON_UNDEFINED).
 * Running a job (binding its JobService, JobParameters, completion) is the
 * next step; nothing here reports a job as run.
 */
final class HostJobScheduler extends IJobScheduler.Default {
    static final String DESCRIPTOR = "android.app.job.IJobScheduler";
    static final String SERVICE = "jobscheduler";
    // JobSchedulerService.MAX_JOBS_PER_APP.
    static final int MAX_JOBS_PER_APP = 150;
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;
    private final Map<String, Map<Integer, JobInfo>> namespaces = new HashMap<>();

    HostJobScheduler(String packageName) {
        this.packageName = packageName;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static String key(String namespace) {
        return namespace == null ? "" : namespace;
    }

    private Map<Integer, JobInfo> jobs(String namespace) {
        Map<Integer, JobInfo> jobs = namespaces.get(key(namespace));
        if (jobs == null) {
            jobs = new LinkedHashMap<>();
            namespaces.put(key(namespace), jobs);
        }
        return jobs;
    }

    private int count() {
        int n = 0;
        for (Map<Integer, JobInfo> jobs : namespaces.values()) {
            n += jobs.size();
        }
        return n;
    }

    @Override
    public synchronized int schedule(String namespace, JobInfo job) {
        if (job.getService() == null || !packageName.equals(job.getService().getPackageName())) {
            throw new IllegalArgumentException("Cannot schedule job in another package: " + job.getService());
        }
        Map<Integer, JobInfo> jobs = jobs(namespace);
        if (!jobs.containsKey(job.getId()) && count() >= MAX_JOBS_PER_APP) {
            throw new IllegalStateException("Apps may not schedule more than " + MAX_JOBS_PER_APP + " distinct jobs");
        }
        jobs.put(job.getId(), job);
        HostLog.record("jobscheduler.schedule " + job.getService().getShortClassName() + " " + job.getId() + " pending");
        return JobScheduler.RESULT_SUCCESS;
    }

    @Override
    public int enqueue(String namespace, JobInfo job, JobWorkItem work) {
        return schedule(namespace, job);
    }

    @Override
    public int scheduleAsPackage(String namespace, JobInfo job, String packageName, int userId, String tag) {
        if (!this.packageName.equals(packageName)) {
            throw new SecurityException("Caller may not schedule jobs for " + packageName);
        }
        return schedule(namespace, job);
    }

    @Override
    public synchronized void cancel(String namespace, int jobId) {
        jobs(namespace).remove(jobId);
    }

    @Override
    public synchronized void cancelAll() {
        namespaces.clear();
    }

    @Override
    public synchronized void cancelAllInNamespace(String namespace) {
        namespaces.remove(key(namespace));
    }

    @Override
    public synchronized Map<String, ParceledListSlice<JobInfo>> getAllPendingJobs() {
        Map<String, ParceledListSlice<JobInfo>> all = new HashMap<>();
        for (Map.Entry<String, Map<Integer, JobInfo>> e : namespaces.entrySet()) {
            all.put(e.getKey().isEmpty() ? null : e.getKey(), new ParceledListSlice<>(new ArrayList<>(e.getValue().values())));
        }
        return all;
    }

    @Override
    public synchronized ParceledListSlice<JobInfo> getAllPendingJobsInNamespace(String namespace) {
        return new ParceledListSlice<>(new ArrayList<>(jobs(namespace).values()));
    }

    @Override
    public synchronized JobInfo getPendingJob(String namespace, int jobId) {
        return jobs(namespace).get(jobId);
    }

    @Override
    public synchronized int getPendingJobReason(String namespace, int jobId) {
        return JobScheduler.PENDING_JOB_REASON_UNDEFINED;
    }

    @Override
    public synchronized int[] getPendingJobReasons(String namespace, int jobId) {
        return new int[] {JobScheduler.PENDING_JOB_REASON_UNDEFINED};
    }

    @Override
    public List<JobInfo> getStartedJobs() {
        return new ArrayList<>();
    }

    @Override
    public boolean canRunUserInitiatedJobs(String packageName) {
        return false;
    }

    @Override
    public boolean hasRunUserInitiatedJobsPermission(String packageName, int userId) {
        return false;
    }
}
