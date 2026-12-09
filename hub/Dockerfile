# SaveRelay Hub as a container - for a Raspberry Pi, NAS (Synology, Unraid, TrueNAS) or home server,
# so your PC doesn't have to stay on.
#
#   docker build -t saverelay-hub hub
#   docker run -d --name saverelay --restart unless-stopped --network host \
#     -v /path/to/saves:/data saverelay-hub
#
# --network host lets consoles find the hub automatically (UDP broadcast). Without it,
# publish the ports (-p 8642:8642 -p 8643:8643/udp) and type the address into each app.
FROM python:3.12-alpine
WORKDIR /app
COPY saverelay_hub.py stfs.py ./
VOLUME /data
EXPOSE 8642 8643/udp
CMD ["python", "-u", "saverelay_hub.py", "--data", "/data"]
