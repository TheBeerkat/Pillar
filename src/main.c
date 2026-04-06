#include <arpa/inet.h>
#include <err.h>
#include <fcntl.h>
#include <math.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define LISTEN_BACKLOG 50
#define ERROR 0
#define WARNING 1
#define MAX_EVENTS 64
#define MAX_BACKOFF 5

int verify_addr(char *addr) {
  // TODO: verify address with regex
  return 0;
}

void cleanup_socket(int sockfd, int type) {
  int down = shutdown(sockfd, SHUT_RDWR);
  if (down == -1) {
    if (type == ERROR)
      err(EXIT_FAILURE, "shutdown failed");
    warn("shutdown failed");
  }

  int closed = close(sockfd);
  if (closed == -1) {
    if (type == ERROR)
      err(EXIT_FAILURE, "close failed");
    warn("close failed");
  }
}

// TODO: implement multiplexing (epoll). only write when client is ready to
void *handle_client(int *sockfd) {
  char readbuffer[1025];
  readbuffer[1024] = '\0';

  int nbytes = read(*sockfd, readbuffer, 1024);
  while (nbytes > 0) nbytes = read(*sockfd, NULL, 1024); // empty out the fd

  char *message = "HTTP/1.1 200 OK\r\n\r\nPillar Online\n";
  int sent = write(*sockfd, message, strlen(message));
  if (sent == -1) {
    // TODO: on failure store bytes in a queue
    warn("send failed");
    cleanup_socket(*sockfd, WARNING);
    return NULL;
  }

  // Cleanup
  cleanup_socket(*sockfd, WARNING);
  return NULL;
}

void register_service(char *port) {
  int sockfd;
  int connected = -1;
  struct addrinfo *result;

  int info = getaddrinfo("localhost", port, NULL, &result);
  if (info != 0) {
    warn("getaddrinfo failed");
    return;
  }

  for (int i = 0; i < 5 && connected == -1; i++) {
    if (i>0) sleep(pow(2, i)); // exponential backoff

    sockfd =
        socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (sockfd == -1) {
      warn("register socket failed");
      freeaddrinfo(result);
      return;
    }

    connected = connect(sockfd, result->ai_addr, result->ai_addrlen);
    if (connected == -1) {
      warn("connect to keystone failed retrying");
      cleanup_socket(sockfd, WARNING);
    }
  }
  if (connected == -1) {
    cleanup_socket(sockfd, ERROR);
    freeaddrinfo(result);
    err(EXIT_FAILURE, "connect to keystone failed completely");
  }

  fprintf(stdout, "Service registration complete\n");
  cleanup_socket(sockfd, WARNING);
  freeaddrinfo(result);
}

int setnonblocking(int sock) {
  int result;
  int flags;

  flags = fcntl(sock, F_GETFL, 0);

  if (flags == -1) {
    return -1;
  }

  flags |= O_NONBLOCK;

  result = fcntl(sock, F_SETFL, flags);
  return result;
}

int main(int argc, char *argv[]) {
  if (argc < 4) {
    err(EXIT_FAILURE, "Must specify IP interface address, Pillar port, Keystone IPC port.");
  }
  if (verify_addr(argv[1])) {
    err(EXIT_FAILURE, "IP interface address verification failed");
  }

  register_service(argv[3]);

  // Initialize socket
  int sockfd = socket(AF_INET6, SOCK_STREAM | SOCK_NONBLOCK, 0);
  if (sockfd == -1) {
    err(EXIT_FAILURE, "socket failed to provide a file descriptor");
  }
  setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &(int){1}, sizeof(int));
  int off = 0;
  setsockopt(sockfd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof(off));

  // Initialize IP interface address
  struct in6_addr addr;
  if (inet_pton(AF_INET6, argv[1], &addr) != 1) {
    err(EXIT_FAILURE, "inet_pton failed — is argv[1] a valid IPv6 address?");
  }

  // Initialize IP socket address (IP interface address + 16-bit port number)
  struct sockaddr_in6 sock_addr;
  memset(&sock_addr, 0, sizeof(sock_addr)); // zero padded struct

  sock_addr.sin6_family = AF_INET6;
  sock_addr.sin6_port = htons(atoi(argv[2]));
  sock_addr.sin6_addr = addr;

  // Assigning name to address i.e. binding
  int binding =
      bind(sockfd, (const struct sockaddr *)&sock_addr, sizeof(sock_addr));
  if (binding == -1) {
    err(EXIT_FAILURE, "bind failed");
  }

  // Listen on socket address
  int listened = listen(sockfd, LISTEN_BACKLOG);
  if (listened == -1) {
    err(EXIT_FAILURE, "listen failed");
  }

  int epollfd = epoll_create1(0);
  if (epollfd == -1) {
    err(EXIT_FAILURE, "epoll create failed");
  }

  struct epoll_event ev, events[MAX_EVENTS];
  ev.events = EPOLLIN;
  ev.data.fd = sockfd;

  if (epoll_ctl(epollfd, EPOLL_CTL_ADD, sockfd, &ev) == -1) {
    err(EXIT_FAILURE, "epoll ctl failed");
  }

  // Accept connections
  while (1) {
    int ndfs = epoll_wait(epollfd, events, MAX_EVENTS, -1);
    if (ndfs == -1) {
      warn("epoll wait failed");
      continue;
    }

    for (int n = 0; n < ndfs; n++) {
      if (events[n].data.fd == sockfd) {
        struct sockaddr peer_sock_addr;
        memset(&peer_sock_addr, 0, sizeof(peer_sock_addr));

        int peer_sock_len = sizeof(peer_sock_addr);

        int accepted_sockfd =
            accept(sockfd, &peer_sock_addr, (socklen_t *)&peer_sock_len);
        if (accepted_sockfd == -1) {
          warn("accept failed");
          continue;
        }

        setnonblocking(accepted_sockfd);
        ev.events = EPOLLIN | EPOLLET;
        ev.data.fd = accepted_sockfd;
        if (epoll_ctl(epollfd, EPOLL_CTL_ADD, accepted_sockfd, &ev) == -1) {
          warn("epoll_ctl(add) failed");
        }
      } else {
        handle_client(&events[n].data.fd);
      }
    }
  }

  return 0;
}
