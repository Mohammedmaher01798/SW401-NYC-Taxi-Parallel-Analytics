# Apache's published Hadoop 3.5.0 image is the Hadoop runtime for this course project.
# We add only g++ and Python so the lab-style C++ Streaming programs can be built
# inside the same Linux environment in which Hadoop will execute them.
FROM apache/hadoop:3.5.0
ENV HADOOP_HOME=/opt/hadoop
ENV HADOOP_CONF_DIR=/opt/hadoop/etc/hadoop
ENV PATH=/opt/hadoop/bin:/opt/hadoop/sbin:$PATH

USER root
RUN mkdir -p /opt/phase3 /tmp/hadoop-root/dfs/name /tmp/hadoop-root/dfs/data && chown -R hadoop:users /tmp/hadoop-root
RUN apt-get update \
    && apt-get install -y --no-install-recommends g++ python3 \
    && rm -rf /var/lib/apt/lists/*

# Return to the non-root Hadoop account used by the Apache image.
COPY start-worker.sh /opt/phase3/start-worker.sh
RUN chmod +x /opt/phase3/start-worker.sh && chown -R hadoop:users /opt/phase3
USER hadoop
