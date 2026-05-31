#include "cmath"
#include "fstream"
#include "iostream"
#include "random"
#include "vector"

double
pareto_random(double alpha, double xm = 1.0)
{
    static std::random_device rd;
    static std::mt19937 gen(rd());
    std::uniform_real_distribution<> dis(0.0, 1.0);
    double U = dis(gen);
    return xm / pow(U, 1.0 / alpha);
}

int
main()
{
    int simulate_time = 10000;
    double alpha_on = 1.2;
    double alpha_off = 1.5;
    double t_on = 20;
    double t_off = 10;
    std::vector<std::vector<double>> onofftime;
    onofftime.resize(10000);
    for (size_t i = 0; i < onofftime.size(); i++)
    {
        double sum_time = 0;
        while (sum_time < simulate_time)
        {
            double t_on_random = pareto_random(alpha_on, t_on);
            double t_off_random = pareto_random(alpha_off, t_off);
            // 取整t_on_random和t_off_random
            int t_on_random_int = (int)t_on_random;
            int t_off_random_int = (int)t_off_random;
            sum_time += t_on_random_int + t_off_random_int;
            onofftime[i].push_back(t_off_random_int / 10 * 10);
            onofftime[i].push_back(t_on_random_int / 10 * 10);
        }
    }
    std::vector<std::vector<double>> onofftime2;
    onofftime2.resize(onofftime.size());
    // 将onoff2[i]的第一项为0，其余项为onoff2[i]为onoff[i-1]前i-1项的和
    std::cout << "1111111111" << std::endl;
    for (size_t i = 0; i < onofftime.size(); i++)
    {
        if (onofftime[i].size() > 0)
        {
            onofftime2[i].push_back(onofftime[i][0]);

            for (size_t j = 1; j < onofftime[i].size(); j++)
            {
                onofftime2[i].push_back(onofftime[i][j] + onofftime2[i][j - 1]);
            }
        }
    }
    std::cout << "1111111111" << std::endl;
    std::ofstream outfile("onofftime.txt");
    for (size_t i = 0; i < onofftime.size(); i++)
    {
        for (size_t j = 0; j < onofftime[i].size(); j++)
        {
            outfile << onofftime[i][j] << " ";
        }
        outfile << std::endl;
    }
    outfile.close();
    outfile.open("onofftime2.txt");
    for (size_t i = 0; i < onofftime2.size(); i++)
    {
        for (size_t j = 0; j < onofftime2[i].size(); j++)
        {
            outfile << onofftime2[i][j] << " ";
        }
        outfile << std::endl;
    }
    outfile.close();
    return 0;
}