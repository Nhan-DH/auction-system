#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "user.h"

static int isLoggedIn = 0;

               
User *createUser(const char *username,
                 const char *password,
                 int status,
                 float score)
{
    User *newUser = malloc(sizeof(User));

    if (newUser == NULL)
    {
        printf("Memory allocation failed!\n");
        return NULL;
    }

    strcpy(newUser->username, username);
    strcpy(newUser->password, password);

    newUser->status = status;
    newUser->score = score;

    newUser->next = NULL;

    return newUser;
}

                               
void addUser(User **head, User *newUser)
{
    if (*head == NULL)
    {
        *head = newUser;
        return;
    }

    User *current = *head;

    while (current->next != NULL)
    {
        current = current->next;
    }
    current->next = newUser;
}

                                           
static User *findUser(User *head, const char *username)
{
    User *current = head;

    while (current != NULL)
    {
        if (strcmp(current->username, username) == 0)
        {
            return current;
        }

        current = current->next;
    }

    return NULL;
}

                                 
static void swapUserData(User *first, User *second)
{
    char username[USERNAME_SIZE];
    char password[PASSWORD_SIZE];
    int status;
    float score;

    strcpy(username, first->username);
    strcpy(password, first->password);
    status = first->status;
    score = first->score;

    strcpy(first->username, second->username);
    strcpy(first->password, second->password);
    first->status = second->status;
    first->score = second->score;

    strcpy(second->username, username);
    strcpy(second->password, password);
    second->status = status;
    second->score = score;
}

                                                         
static void bubbleSortByScoreDesc(User *head)
{
    if (head == NULL)
    {
        return;
    }

    int swapped;
    User *current;
    User *last = NULL;

    do
    {
        swapped = 0;
        current = head;

        while (current->next != last)
        {
            if (current->score < current->next->score)
            {
                swapUserData(current, current->next);
                swapped = 1;
            }

            current = current->next;
        }

        last = current;
    }
    while (swapped);
}

                                                                                         
static int binarySearchFirstScoreGreaterThan(User **users,
                                             int count,
                                             float target)
{
    int left = 0;
    int right = count - 1;
    int result = -1;

    while (left <= right)
    {
        int mid = left + (right - left) / 2;

        if (users[mid]->score > target)
        {
            result = mid;
            right = mid - 1;
        }
        else
        {
            left = mid + 1;
        }
    }

    return result;
}

                            
User *loadUsers(void)
{
    FILE *file = fopen("user.txt", "r");

    if (file == NULL)
    {
          
                                             
           
        file = fopen("user.txt", "w");
        if (file == NULL)
        {
            perror("Cannot create user.txt");
            return NULL;
        }

        fclose(file);

        return NULL;
    }

    User *head = NULL;

    char line[200];

    while (fgets(line, sizeof(line), file) != NULL)
    {
        char username[USERNAME_SIZE];
        char password[PASSWORD_SIZE];

        int status;
        float score;
          
                                 
                                         
           
        if (sscanf(line,
                 "%49[^:]:%49[^:]:%d:%f",
                   username,
                   password,
                   &status,
                   &score) != 4)
        {
            printf("Warning: invalid data in user.txt\n");
            continue;
        }

        User *newUser = createUser(
            username,
            password,
            status,
            score
        );

        if (newUser == NULL)
        {
            fclose(file);
            return head;
        }

        addUser(&head, newUser);
    }

    fclose(file);

    return head;
}



                                  
int saveUsers(User *head)
{
    FILE *file = fopen("user.txt", "w");

    if (file == NULL)
    {
        perror("Cannot open user.txt");
        return 0;
    }

    User *current = head;

    while (current != NULL)
    {
        fprintf(file,
                "%s:%s:%d:%.2f\n",
                current->username,
                current->password,
                current->status,
                current->score);

        current = current->next;
    }

    fclose(file);

    return 1;
}


                     
void registerUser(User **head)
{
    char username[USERNAME_SIZE];
    char password[PASSWORD_SIZE];

    float score;

    printf("\n");
    printf("===== REGISTER =====\n");
   
                       
    printf("Enter username: ");
    scanf("%49s", username);
                                           
    User *existingUser = findUser(*head, username);

    if (existingUser != NULL)
    {
        printf("Error: Username already exists!\n");
        return;
    }
                       
    printf("Enter password: ");
    scanf("%49s", password);
                    
    printf("Enter score: ");
    scanf("%f", &score);
                                             
    User *newUser = createUser(
        username,
        password,
        0,
        score
    );
                                                         
    if (newUser == NULL)
    {
        printf("Error: Cannot create user!\n");
        return;
    }
                                    
    addUser(head, newUser);
                                              
    if (saveUsers(*head))
    {
        printf("Register successfully!\n");
    }
    else
    {
        printf("Error: Cannot save user to user.txt!\n");
    }
}

                    
void signIn(User **head)
{
    char username[USERNAME_SIZE];
    char password[PASSWORD_SIZE];

    int wrongCounts = 0;

    printf("\n");
    printf("===== SIGN IN =====\n");

                       
    printf("Enter username: ");
    scanf("%49s", username);

                                     
    User *user = findUser(*head, username);

                                    
    if (user == NULL)
    {
        printf("Error: Username does not exist!\n");
        return;
    }

                                                 
    if (user->status == 1)
    {
        printf("Error: Account is blocked!\n");
        return;
    }
                                           
                                       
    while (wrongCounts <= 3)
    {
                           
        printf("Enter password: ");
        scanf("%49s", password);

                                                 
        if (strcmp(user->password, password) == 0)
        {
            isLoggedIn = 1;
            printf("Login successful!\n");
            return;
        }

                                                 
        wrongCounts++;

        printf("Error: Incorrect password!\n");
                                                
        if (wrongCounts > 3)
        {
            if (user != NULL)
            {
                user->status = 1;
            }
                                                             
            if (saveUsers(*head))
            {
                printf("Account has been blocked!\n");
            }
            else
            {
                printf("Error: Cannot update user.txt!\n");
            }
            return;
        }
    }
}

                   
void searchUser(User *head)
{
    char username[USERNAME_SIZE];

    printf("\n");
    printf("===== SEARCH =====\n");

    if (!isLoggedIn)
    {
        printf("Error: You must sign in first!\n");
        return;
    }

    printf("Enter username: ");
    scanf("%49s", username);

    User *user = findUser(head, username);

    if (user == NULL)
    {
        printf("Error: Username does not exist!\n");
        return;
    }

    printf("Username: %s\n", user->username);
    printf("Status: %s\n", user->status == 0 ? "active" : "blocked");
}

                          
void sortAndSearchUsers(User *head)
{
    int count = 0;
    User *current = head;

    printf("\n");
    printf("===== SORT & SEARCH =====\n");

    while (current != NULL)
    {
        count++;
        current = current->next;
    }

    if (count == 0)
    {
        printf("Error: No user data available!\n");
        return;
    }

    bubbleSortByScoreDesc(head);

    printf("Sorted list by score (descending):\n");
    current = head;
    while (current != NULL)
    {
        printf("Username: %s, Score: %.2f\n", current->username, current->score);
        current = current->next;
    }

    User **users = malloc(sizeof(User *) * count);

    if (users == NULL)
    {
        printf("Error: Memory allocation failed!\n");
        return;
    }

    current = head;
    for (int index = 0; index < count; index++)
    {
        users[index] = current;
        current = current->next;
    }

    int foundIndex = binarySearchFirstScoreGreaterThan(users, count, 5.0f);

    if (foundIndex == -1)
    {
        printf("No account has score > 5.00\n");
    }
    else
    {
        printf("\nFirst account with score > 5.00:\n");
        printf("Username: %s\n", users[foundIndex]->username);
        printf("Score: %.2f\n", users[foundIndex]->score);
    }

    free(users);
}

