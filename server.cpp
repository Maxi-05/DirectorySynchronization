#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/inotify.h>
#include <dirent.h>
#include <errno.h>
#include <map>
#include <string>

#define MAX_CLIENTS 10
#define MAX_LEN 1024
#define EVENT_SIZE  (sizeof(struct inotify_event))
#define BUF_LEN     (1024 * (EVENT_SIZE + 16))

typedef struct {
    int skt;
    struct sockaddr_in addr;
    char ignore_list[256];
} client;

client clients[MAX_CLIENTS];
char sync_dir[MAX_LEN];
int in_fd;
pthread_mutex_t clients_mutex = PTHREAD_MUTEX_INITIALIZER;
std::map<int, std::string> path;
std::map<int, std::string> mv_dirs;
std::map<int, std::string> mv_files;

void *handle_client(void *arg);
void *watch_dir(void *arg);
void update_clients(const char *msg, const char *filename);
int ignore(client *client, const char *filename);
void add_watch_recursive(const char *dir);

void *handle_client(void *arg){

    client *client1 = (client *)arg;
    char buffer[256];
    int bytes_read = recv(client1->skt, buffer, sizeof(buffer), 0);
    if (bytes_read > 0){
        buffer[bytes_read] = '\0';
        strncpy(client1->ignore_list, buffer, sizeof(client1->ignore_list));
        printf("Client connected with address: %s\n", inet_ntoa(client1->addr.sin_addr));
    }
    return NULL;

}

void *watch_dir(void *arg){
    char buffer[BUF_LEN];
    
    while(1){
        int len = read(in_fd, buffer, BUF_LEN);
        if (len < 0){
            perror("Read error on inotify");
            continue;
        }

        int i = 0;
        while(i < len){
            struct inotify_event *event = (struct inotify_event *)&buffer[i];
            if(event->len){
                char msg[512];
                char full_path[MAX_LEN];
                std::string parent_dir = path[event->wd];
                std::string event_name = event->name;
                snprintf(full_path, sizeof(full_path), "%s/%s", parent_dir.c_str(), event_name.c_str());
                char rel_path[MAX_LEN];
                snprintf(rel_path, sizeof(rel_path), "%s", full_path + strlen(sync_dir) + 1);
                if(event->mask & IN_CREATE){
                    if(event->mask & IN_ISDIR){
                        snprintf(msg, sizeof(msg), "1d %s ", rel_path);
                        char new_dir[MAX_LEN];
                        snprintf(new_dir, sizeof(new_dir), "%s/%s", sync_dir, rel_path);
                        add_watch_recursive(new_dir);
                    }else{
                        snprintf(msg, sizeof(msg), "1f %s ", rel_path);
                    }
                }
                else if(event->mask & IN_DELETE){
                    if(event->mask & IN_ISDIR){
                        snprintf(msg, sizeof(msg), "2d %s ", rel_path);
                    }else{
                        snprintf(msg, sizeof(msg), "2f %s ", rel_path);
                    }
                }
                else if(event->mask & IN_MOVED_FROM){
                    if(event->mask & IN_ISDIR){
                        snprintf(msg, sizeof(msg), "3d %s ", rel_path);
                        mv_dirs[event->wd] = rel_path;
                        inotify_rm_watch(in_fd, event->wd);
                    }else{
                        snprintf(msg, sizeof(msg), "3f %s ", rel_path);
                        mv_files[event->wd] = rel_path;
                    }
                }
                else if(event->mask & IN_MOVED_TO){
                    if(event->mask & IN_ISDIR){
                        std::string old_path = mv_dirs.count(event->wd) ? mv_dirs[event->wd] : "";
                        snprintf(msg, sizeof(msg), "4d %s ", rel_path);
                        if(!old_path.empty()){
                            printf("Directory moved/renamed: %s -> %s\n", old_path.c_str(), rel_path);
                            mv_dirs.erase(event->wd);
                        }
                        char new_dir[MAX_LEN];
                        snprintf(new_dir, sizeof(new_dir), "%s/%s", sync_dir, rel_path);
                        add_watch_recursive(new_dir);
                    }else{
                        std::string old_path = mv_files.count(event->wd) ? mv_files[event->wd] : "";
                        snprintf(msg, sizeof(msg), "4f %s ", rel_path);
                        if(!old_path.empty()){
                            printf("File moved/renamed: %s -> %s\n", old_path.c_str(), rel_path);
                            mv_files.erase(event->wd);
                        }
                    }
                }
                update_clients(msg, event->name);
            }
            i += EVENT_SIZE + event->len;
        }
    }
    return NULL;

}

void update_clients(const char *msg, const char *filename){
    pthread_mutex_lock(&clients_mutex);
    for(int i = 0; i < MAX_CLIENTS; i++){
        if(clients[i].skt != 0){
            if(!ignore(&clients[i], filename)){
                send(clients[i].skt, msg, strlen(msg), 0);
            }
        }
    }
    pthread_mutex_unlock(&clients_mutex);

}

int ignore(client *client, const char *filename){
    char ignore_list[256];
    strncpy(ignore_list, client->ignore_list, sizeof(ignore_list));
    ignore_list[255] = '\0';
    const char *ext = strrchr(filename, '.');
    char *token = strtok(ignore_list, ",");
    while(token){
        if(ext && strcmp(token, ext) == 0){
            return 1;
        }
        token = strtok(NULL, ",");
    }
    return 0;

}

void add_watch_recursive(const char *dir){
    int wd = inotify_add_watch(in_fd, dir, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO);
    if(wd < 0){
        perror("Inotify add watch failed");
        exit(EXIT_FAILURE);
    }
    path[wd] = dir;
    DIR *d = opendir(dir);
    if(!d){
        return;
    }
    struct dirent *entry;
    while((entry = readdir(d))){
        if(strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0){
            continue;
        }
        char full_path[MAX_LEN];
        snprintf(full_path, sizeof(full_path), "%s/%s", dir, entry->d_name);
        if(entry->d_type == DT_DIR){
            add_watch_recursive(full_path);
        }
    }
    closedir(d);
}

int main(int argc, char* argv[]){
    strncpy(sync_dir, argv[1], MAX_LEN);
    int port = atoi(argv[2]);
    int max_clients = atoi(argv[3]);

    int server_fd, client_fd;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_len = sizeof(client_addr);
    pthread_t thread_watcher, thread_client;

    if ((server_fd = socket(AF_INET, SOCK_STREAM, 0)) == -1){
        perror("Socket failed");
        exit(EXIT_FAILURE);
    }

    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(port);

    if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) == -1){
        perror("Bind failed");
        exit(EXIT_FAILURE);
    }

    if(listen(server_fd, max_clients) == -1){
        perror("Listen failed");
        exit(EXIT_FAILURE);
    }

    in_fd = inotify_init();
    if (in_fd < 0){
        perror("Inotify initialization failed");
        exit(EXIT_FAILURE);
    }
    int wd = inotify_add_watch(in_fd, sync_dir, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO);
    add_watch_recursive(sync_dir);
    if (wd < 0){
        perror("Inotify add watch failed");
        exit(EXIT_FAILURE);
    }

    pthread_create(&thread_watcher, NULL, watch_dir, NULL);

    while(1){
        client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_len);
        if (client_fd < 0){
            perror("Accept failed");
            continue;
        }

        pthread_mutex_lock(&clients_mutex);
        for (int i = 0; i < max_clients; i++){
            if (clients[i].skt == 0){
                clients[i].skt = client_fd;
                clients[i].addr = client_addr;
                pthread_create(&thread_client, NULL, handle_client, (void *)&clients[i]);
                break;
            }
        }
        pthread_mutex_unlock(&clients_mutex);
    }

    close(server_fd); 
    return 0;
}