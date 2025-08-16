#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <map>
#include <string>

#define BUF_LEN 1024
#define DEFAULT_PORT 8089

char sync_dir[BUF_LEN];
char ignore_list[BUF_LEN];
int server_fd;
std::map<std::string, std::string> mv_paths;

void read_ignore_list(const char *ignore_list_file);
void *listen_for_updates(void *arg);

void *listen_for_updates(void *arg){

    char buffer[BUF_LEN];

    while(1){
        int bytes = recv(server_fd, buffer, BUF_LEN, 0);
        if(bytes <= 0){
            printf("Disconnected from server.\n");
            break;
        }
        buffer[bytes-1] = '\0';

        char event_type = buffer[0];
        char object_type = buffer[1];
        char *name = buffer + 3;

        char full_path[BUF_LEN];
        snprintf(full_path, sizeof(full_path), "%s/%s", sync_dir, name);

        switch(event_type){
            case '1':
                if(object_type == 'd'){
                    mkdir(full_path, 0777);
                }else if(object_type == 'f'){
                    FILE *file = fopen(full_path, "w");
                    if(file == NULL){
                        perror("Error creating file");
                    }
                }
                break;
            
            case '2':
                if(object_type == 'd'){
                    rmdir(full_path);
                }else if(object_type == 'f'){
                    remove(full_path);
                }
                break;
            
            case '3':
                if(object_type == 'd'){
                    mv_paths[std::string(full_path)] = std::string(full_path);
                }else if(object_type == 'f'){
                    mv_paths[std::string(full_path)] = std::string(full_path);
                }
                break;

            case '4':
                 for(auto it = mv_paths.begin(); it != mv_paths.end(); it++){
                     if(rename(it->second.c_str(), full_path) 
                     != 0){
                         perror("Error moving file");
                     }
                     mv_paths.erase(it);
                     break;
                 }
                    break;
                
        }
    }
    return NULL;
}

void read_ignore_list(const char *ignore_list_file){

    FILE *file = fopen(ignore_list_file, "r");
    if(file == NULL){
        perror("Error opening ignore list file");
        exit(EXIT_FAILURE);
    }
    fread(ignore_list, 1, BUF_LEN, file);
    fclose(file);
    strtok(ignore_list, "\n");
}

int main(int argc, char* argv[]){
    if(argc != 4){
        fprintf(stderr, "Usage: %s <server_ip> <sync_directory> <ignore_list_file>\n", argv[0]);
        exit(EXIT_FAILURE);
    }

    strncpy(sync_dir, argv[2], BUF_LEN);
    read_ignore_list(argv[3]);

    struct sockaddr_in server_addr;
    if((server_fd = socket(AF_INET, SOCK_STREAM, 0)) == -1){
        perror("Socket failed");
        exit(EXIT_FAILURE);
    }

    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(DEFAULT_PORT);
    if(inet_pton(AF_INET, argv[1], &server_addr.sin_addr) <= 0){
        perror("Invalid address");
        exit(EXIT_FAILURE);
    }

    if(connect(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0){
        perror("Connection failed");
        exit(EXIT_FAILURE);
    }

    send(server_fd, ignore_list, strlen(ignore_list), 0);
    printf("Connected to server. Listening for updates...\n");

    pthread_t update_thread;
    pthread_create(&update_thread, NULL, listen_for_updates, NULL);
    pthread_join(update_thread, NULL);

    close(server_fd);
    return 0;

}

