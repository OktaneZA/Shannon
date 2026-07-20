# Shannon usage service - amd64 (Synology DS723+ / Ryzen R1600)
FROM node:20-alpine

WORKDIR /app
COPY index.js ./

# Credentials live on a mounted volume, never in the image.
VOLUME ["/data"]
ENV DATA_DIR=/data PORT=8787 NODE_ENV=production

EXPOSE 8787

# Runs as root deliberately. Synology bind-mounts are typically root-owned, and a
# non-root uid cannot write /data/credentials.json there - which would break the
# refresh chain, since the rotating refresh token MUST persist. DSM ACLs are
# granted to named users and do not map to the container's numeric uid, so
# running as root is the reliable option for this deployment target.

HEALTHCHECK --interval=60s --timeout=5s --start-period=10s --retries=3 \
  CMD node -e "fetch('http://127.0.0.1:'+(process.env.PORT||8787)+'/health').then(r=>process.exit(r.ok?0:1)).catch(()=>process.exit(1))"

CMD ["node", "index.js"]
