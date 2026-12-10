FROM alpine:3.22
RUN apk add --no-cache git openssh-client flock
COPY notes-sync.known_hosts /etc/notes-sync/known_hosts
COPY notes-sync.sh /usr/local/bin/notes-sync
RUN chmod 755 /usr/local/bin/notes-sync
CMD ["notes-sync"]
